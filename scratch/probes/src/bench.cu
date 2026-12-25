// Spatial-sharing probe: CUDA heartbeat / CUDA hog / EGL-GL hog, optionally in one process.
// Heartbeat = persistent kernel logging %globaltimer gaps. A gap >> a few us means the
// context was descheduled (time slice / preemption). No gaps = it ran concurrently.
#include <cuda_runtime.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <vector>
#include <algorithm>
#include <thread>
#include <string>

#define CK(x) do { cudaError_t e = (x); if (e != cudaSuccess) { fprintf(stderr, "CUDA %s @%d: %s\n", #x, __LINE__, cudaGetErrorString(e)); exit(2);} } while (0)

static uint64_t now_ns() { timespec t; clock_gettime(CLOCK_REALTIME, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
static void wait_until(uint64_t ep) { while (now_ns() < ep) usleep(200); }

// ---------------------------------------------------------------- CUDA
__device__ __forceinline__ unsigned long long gtimer() { unsigned long long t; asm volatile("mov.u64 %0, %%globaltimer;" : "=l"(t)); return t; }

__global__ void hb_kernel(unsigned long long dur, unsigned long long thr, unsigned long long *gaps, unsigned *n, unsigned cap, unsigned long long *tot) {
  if (threadIdx.x) return;
  unsigned long long t0 = gtimer(), prev = t0, now, stalled = 0, iters = 0;
  while (((now = gtimer()) - t0) < dur) {
    unsigned long long d = now - prev;
    if (d > thr) { if (blockIdx.x == 0) { unsigned i = atomicAdd(n, 1u); if (i < cap) gaps[i] = d; } stalled += d; }
    prev = now; iters++;
  }
  if (blockIdx.x == 0) { tot[0] = stalled; tot[1] = now - t0; tot[2] = iters; }
}

__global__ void hog_kernel(float *out, int iters) {
  float a = threadIdx.x * 0.001f, b = 1.0001f;
  for (int i = 0; i < iters; i++) { a = fmaf(a, b, 0.5f); b = fmaf(b, a, 0.25f) * 0.999f; }
  if (a == 1234.5f) out[0] = a;
}

static void run_hb(double secs, uint64_t epoch, int nblk, const char *tag) {
  const unsigned cap = 1 << 16; unsigned long long *gaps, *tot; unsigned *n;
  CK(cudaFree(0));
  CK(cudaMalloc(&gaps, cap * 8)); CK(cudaMalloc(&tot, 24)); CK(cudaMalloc(&n, 4));
  CK(cudaMemset(n, 0, 4)); CK(cudaMemset(tot, 0, 24));
  hb_kernel<<<1, 32>>>(1000000, 1000, gaps, n, cap, tot); CK(cudaDeviceSynchronize()); CK(cudaMemset(n, 0, 4));  // warm
  wait_until(epoch);
  hb_kernel<<<nblk, 32>>>((unsigned long long)(secs * 1e9), 100000ull /*100us*/, gaps, n, cap, tot);
  CK(cudaDeviceSynchronize());
  unsigned h_n; unsigned long long h_tot[3]; CK(cudaMemcpy(&h_n, n, 4, cudaMemcpyDeviceToHost)); CK(cudaMemcpy(h_tot, tot, 24, cudaMemcpyDeviceToHost));
  std::vector<unsigned long long> g(std::min(h_n, cap)); if (!g.empty()) CK(cudaMemcpy(g.data(), gaps, g.size() * 8, cudaMemcpyDeviceToHost));
  std::sort(g.begin(), g.end());
  double mx = g.empty() ? 0 : g.back() / 1e3, p50 = g.empty() ? 0 : g[g.size() / 2] / 1e3;
  printf("RESULT %s hb gaps=%u stalled_frac=%.4f max_gap_us=%.0f median_gap_us=%.0f loop_iters=%llu\n", tag, h_n, (double)h_tot[0] / h_tot[1], mx, p50, h_tot[2]);
  fflush(stdout);
}

static void run_hog(double secs, uint64_t epoch, int pct, int iters, const char *tag) {
  cudaDeviceProp p; CK(cudaGetDeviceProperties(&p, 0));
  int blocks = std::max(1, p.multiProcessorCount * pct / 100); float *o; CK(cudaMalloc(&o, 4));
  hog_kernel<<<blocks, 1024>>>(o, iters); CK(cudaDeviceSynchronize());
  wait_until(epoch);
  uint64_t t0 = now_ns(), end = t0 + (uint64_t)(secs * 1e9); long launches = 0;
  std::vector<double> lat;
  while (now_ns() < end) { uint64_t a = now_ns(); hog_kernel<<<blocks, 1024>>>(o, iters); CK(cudaDeviceSynchronize()); lat.push_back((now_ns() - a) / 1e3); launches++; }
  std::sort(lat.begin(), lat.end());
  printf("RESULT %s hog blocks=%d/%d launches_per_s=%.1f lat_med_us=%.0f lat_p99_us=%.0f lat_max_us=%.0f\n", tag, blocks, p.multiProcessorCount,
         launches / ((now_ns() - t0) / 1e9), lat[lat.size() / 2], lat[lat.size() * 99 / 100], lat.back());
  fflush(stdout);
}

// ---------------------------------------------------------------- EGL / GL
#define GLP(T, n) static T n = (T)eglGetProcAddress(#n)
static EGLDeviceEXT pick_device(const char *pci) {
  auto qd = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT");
  auto qs = (PFNEGLQUERYDEVICESTRINGEXTPROC)eglGetProcAddress("eglQueryDeviceStringEXT");
  auto qa = (PFNEGLQUERYDEVICEATTRIBEXTPROC)eglGetProcAddress("eglQueryDeviceAttribEXT");
  EGLDeviceEXT devs[32]; EGLint n = 0; qd(32, devs, &n);
  EGLDeviceEXT sel = 0;
  for (int i = 0; i < n; i++) {
    const char *drm = qs(devs[i], EGL_DRM_DEVICE_FILE_EXT); EGLAttrib cuda = -1;
    if (qa) qa(devs[i], 0x323A /*EGL_CUDA_DEVICE_NV*/, &cuda);
    char link[512] = "", path[512];
    if (drm) { snprintf(path, sizeof path, "/sys/class/drm/%s/device", strrchr(drm, '/') + 1); ssize_t r = readlink(path, link, sizeof link - 1); if (r > 0) link[r] = 0; }
    bool match = pci && *link && strstr(link, pci);
    fprintf(stderr, "EGL dev %d drm=%s pci=%s cuda_ord=%ld%s\n", i, drm ? drm : "-", link, (long)cuda, match ? " <== SELECTED" : "");
    if (match && !sel) sel = devs[i];
  }
  if (!sel) { fprintf(stderr, "no PCI match for %s; using device 0\n", pci ? pci : "(null)"); sel = devs[0]; }
  return sel;
}

static void run_gl(double secs, uint64_t epoch, int W, int H, int iters, int draws, const char *pci, const char *tag) {
  auto getdpy = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
  EGLDisplay d = getdpy(EGL_PLATFORM_DEVICE_EXT, pick_device(pci), NULL);
  EGLint maj, min; if (!eglInitialize(d, &maj, &min)) { fprintf(stderr, "eglInitialize failed 0x%x\n", eglGetError()); exit(3); }
  eglBindAPI(EGL_OPENGL_API);
  EGLint ca[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE}; EGLConfig cfg; EGLint nc;
  eglChooseConfig(d, ca, &cfg, 1, &nc);
  EGLint cx[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5, EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
  EGLContext c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, cx);
  if (c == EGL_NO_CONTEXT) { fprintf(stderr, "eglCreateContext failed 0x%x\n", eglGetError()); exit(3); }
  if (!eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) { fprintf(stderr, "MakeCurrent failed 0x%x\n", eglGetError()); exit(3); }
  GLP(PFNGLCREATESHADERPROC, glCreateShader); GLP(PFNGLSHADERSOURCEPROC, glShaderSource); GLP(PFNGLCOMPILESHADERPROC, glCompileShader);
  GLP(PFNGLGETSHADERIVPROC, glGetShaderiv); GLP(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog);
  GLP(PFNGLCREATEPROGRAMPROC, glCreateProgram); GLP(PFNGLATTACHSHADERPROC, glAttachShader); GLP(PFNGLLINKPROGRAMPROC, glLinkProgram); GLP(PFNGLUSEPROGRAMPROC, glUseProgram);
  GLP(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers); GLP(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer); GLP(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D);
  GLP(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays); GLP(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray);
  GLP(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation); GLP(PFNGLUNIFORM1FPROC, glUniform1f); GLP(PFNGLUNIFORM1IPROC, glUniform1i);
  fprintf(stderr, "GL_RENDERER=%s GL_VERSION=%s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
  const char *vs = "#version 450 core\nvoid main(){vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);gl_Position=vec4(p*2.0-1.0,0,1);}\n";
  const char *fs = "#version 450 core\nuniform int iters;uniform float t;out vec4 o;\n"
                   "void main(){float a=gl_FragCoord.x*0.001+t,b=gl_FragCoord.y*0.001;for(int i=0;i<iters;i++){a=sin(a*1.0001+b);b=cos(b*0.9999+a);}o=vec4(a,b,a*b,1);}\n";
  auto mk = [&](GLenum ty, const char *s) { GLuint sh = glCreateShader(ty); glShaderSource(sh, 1, &s, NULL); glCompileShader(sh); GLint ok; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[2048]; glGetShaderInfoLog(sh, 2048, NULL, l); fprintf(stderr, "shader: %s\n", l); exit(4);} return sh; };
  GLuint pr = glCreateProgram(); glAttachShader(pr, mk(GL_VERTEX_SHADER, vs)); glAttachShader(pr, mk(GL_FRAGMENT_SHADER, fs)); glLinkProgram(pr); glUseProgram(pr);
  GLuint tex, fbo, vao; glGenTextures(1, &tex); glBindTexture(GL_TEXTURE_2D, tex); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, W, H, 0, GL_RGBA, GL_FLOAT, NULL);
  glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo); glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  glGenVertexArrays(1, &vao); glBindVertexArray(vao); glViewport(0, 0, W, H);
  glUniform1i(glGetUniformLocation(pr, "iters"), iters);
  GLint tl = glGetUniformLocation(pr, "t");
  for (int i = 0; i < 3; i++) { glUniform1f(tl, i); glDrawArrays(GL_TRIANGLES, 0, 3); } glFinish();
  wait_until(epoch);
  uint64_t t0 = now_ns(), end = t0 + (uint64_t)(secs * 1e9); long frames = 0; std::vector<double> lat;
  while (now_ns() < end) { uint64_t a = now_ns(); for (int k = 0; k < draws; k++) { glUniform1f(tl, (float)frames + k); glDrawArrays(GL_TRIANGLES, 0, 3); } glFinish(); lat.push_back((now_ns() - a) / 1e3); frames++; }
  std::sort(lat.begin(), lat.end());
  printf("RESULT %s gl %dx%d iters=%d frames_per_s=%.1f lat_med_us=%.0f lat_p99_us=%.0f lat_max_us=%.0f\n", tag, W, H, iters, frames / ((now_ns() - t0) / 1e9), lat[lat.size() / 2], lat[lat.size() * 99 / 100], lat.back());
  fflush(stdout);
}

int main(int argc, char **argv) {
  // bench <mode: hb|hog|gl|both> <secs> <epoch_ns> <tag> [k=v ...]
  if (argc < 5) { fprintf(stderr, "usage\n"); return 1; }
  std::string mode = argv[1]; double secs = atof(argv[2]); uint64_t ep = strtoull(argv[3], 0, 10); const char *tag = argv[4];
  int pct = 50, iters = 20000, W = 1920, H = 1080, giters = 200, draws = 1, hbblk = 4; const char *pci = getenv("GL_PCI");
  for (int i = 5; i < argc; i++) { int v; if (sscanf(argv[i], "pct=%d", &v) == 1) pct = v; else if (sscanf(argv[i], "iters=%d", &v) == 1) iters = v; else if (sscanf(argv[i], "giters=%d", &v) == 1) giters = v;
    else if (sscanf(argv[i], "W=%d", &v) == 1) W = v; else if (sscanf(argv[i], "H=%d", &v) == 1) H = v; else if (sscanf(argv[i], "draws=%d", &v) == 1) draws = v; else if (sscanf(argv[i], "hbblk=%d", &v) == 1) hbblk = v; }
  if (mode == "hb") run_hb(secs, ep, hbblk, tag);
  else if (mode == "hog") run_hog(secs, ep, pct, iters, tag);
  else if (mode == "gl") run_gl(secs, ep, W, H, giters, draws, pci, tag);
  else if (mode == "both") { std::thread a([&] { run_hb(secs, ep, hbblk, tag); }); std::thread b([&] { run_gl(secs, ep, W, H, giters, draws, pci, tag); }); a.join(); b.join(); }
  else if (mode == "bothhog") { std::thread a([&] { run_hog(secs, ep, pct, iters, tag); }); std::thread b([&] { run_gl(secs, ep, W, H, giters, draws, pci, tag); }); a.join(); b.join(); }
  return 0;
}
