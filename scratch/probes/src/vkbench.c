// One VkDevice: graphics queue (heavy fragment shader, offscreen) + heartbeat on another queue.
// Heartbeat = persistent kernel logging realtime-clock gaps; either a SPIR-V compute shader ("spv")
// or a CUDA cubin launched with VK_NVX_binary_import ("cubin"). Gaps >> 1us => context descheduled.
#define _GNU_SOURCE
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>

#define VK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { fprintf(stderr, "VK %s = %d @%d\n", #x, r_, __LINE__); exit(2);} } while (0)
static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_REALTIME, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
static void wait_until(uint64_t ep) { while (now_ns() < ep) usleep(200); }
static int cmpu64(const void *a, const void *b) { uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }

static VkPhysicalDevice pd; static VkDevice dev; static VkPhysicalDeviceMemoryProperties mp;
static uint32_t find_mem(uint32_t bits, VkMemoryPropertyFlags f) {
  for (uint32_t i = 0; i < mp.memoryTypeCount; i++) if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & f) == f) return i;
  fprintf(stderr, "no mem type\n"); exit(2);
}
static void *readfile(const char *p, size_t *n) { FILE *f = fopen(p, "rb"); if (!f) { fprintf(stderr, "open %s\n", p); exit(2); } fseek(f, 0, SEEK_END); *n = ftell(f); fseek(f, 0, SEEK_SET); void *b = malloc(*n); fread(b, 1, *n, f); fclose(f); return b; }
static VkShaderModule mkshader(const char *p) { size_t n; void *b = readfile(p, &n); VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0, n, b}; VkShaderModule m; VK(vkCreateShaderModule(dev, &ci, 0, &m)); return m; }
static void mkbuf(VkDeviceSize sz, VkBufferUsageFlags u, VkMemoryPropertyFlags mf, VkBuffer *b, VkDeviceMemory *m) {
  VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, 0, 0, sz, u, VK_SHARING_MODE_EXCLUSIVE}; VK(vkCreateBuffer(dev, &bi, 0, b));
  VkMemoryRequirements rq; vkGetBufferMemoryRequirements(dev, *b, &rq);
  VkMemoryAllocateFlagsInfo fi = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, 0, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
  VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, (u & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) ? &fi : 0, rq.size, find_mem(rq.memoryTypeBits, mf)};
  VK(vkAllocateMemory(dev, &ai, 0, m)); VK(vkBindBufferMemory(dev, *b, *m, 0));
}

// ------------------------------------------------------------------ args
static double secs = 8; static uint64_t epoch; static const char *tag = "t";
static int do_gfx = 0, gfx_qf = 0, gfx_q = 0; static const char *hbmode = "none"; static int hb_qf = 2, hb_q = 0; static int iters = 200, W = 1920, H = 1080, HBWG = 4;
static VkQueue gq, hq; static uint32_t qfams;

// ------------------------------------------------------------------ gfx
static void *gfx_thread(void *arg) {
  VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, 0, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_R16G16B16A16_SFLOAT, {W, H, 1}, 1, 1, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, 0, VK_IMAGE_LAYOUT_UNDEFINED};
  VkImage img; VK(vkCreateImage(dev, &ii, 0, &img)); VkMemoryRequirements rq; vkGetImageMemoryRequirements(dev, img, &rq);
  VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, rq.size, find_mem(rq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)}; VkDeviceMemory im; VK(vkAllocateMemory(dev, &ai, 0, &im)); VK(vkBindImageMemory(dev, img, im, 0));
  VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, 0, 0, img, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R16G16B16A16_SFLOAT, {0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}}; VkImageView iv; VK(vkCreateImageView(dev, &vi, 0, &iv));
  VkPushConstantRange pr = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8}; VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 0, 0, 1, &pr}; VkPipelineLayout pl; VK(vkCreatePipelineLayout(dev, &li, 0, &pl));
  VkShaderModule vs = mkshader("g.vert.spv"), fs = mkshader("g.frag.spv");
  VkPipelineShaderStageCreateInfo st[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main"}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main"}};
  VkPipelineVertexInputStateCreateInfo vin = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, 0, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
  VkViewport vp = {0, 0, W, H, 0, 1}; VkRect2D sc = {{0, 0}, {W, H}}; VkPipelineViewportStateCreateInfo vps = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, 0, 0, 1, &vp, 1, &sc};
  VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, 0, 0, 0, 0, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_COUNTER_CLOCKWISE, 0, 0, 0, 0, 1.0f};
  VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, 0, 0, VK_SAMPLE_COUNT_1_BIT};
  VkPipelineColorBlendAttachmentState ba = {0, 0, 0, 0, 0, 0, 0, 0xF}; VkPipelineColorBlendStateCreateInfo cb = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, 0, 0, 1, &ba};
  VkFormat fmt = VK_FORMAT_R16G16B16A16_SFLOAT; VkPipelineRenderingCreateInfo rci = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, 0, 0, 1, &fmt};
  VkGraphicsPipelineCreateInfo gp = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &rci, 0, 2, st, &vin, &ia, 0, &vps, &rs, &ms, 0, &cb, 0, pl};
  VkPipeline pipe; VK(vkCreateGraphicsPipelines(dev, 0, 1, &gp, 0, &pipe));
  VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, 0, 0, gfx_qf}; VkCommandPool pool; VK(vkCreateCommandPool(dev, &pci, 0, &pool));
  VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, 0, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}; VkCommandBuffer cb1; VK(vkAllocateCommandBuffers(dev, &cai, &cb1));
  VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; VK(vkBeginCommandBuffer(cb1, &bi));
  VkImageMemoryBarrier ib = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, 0, 0, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, img, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  vkCmdPipelineBarrier(cb1, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, 0, 0, 0, 1, &ib);
  VkRenderingAttachmentInfo ca = {VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, 0, iv, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, 0, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_STORE};
  VkRenderingInfo ri = {VK_STRUCTURE_TYPE_RENDERING_INFO, 0, 0, {{0, 0}, {W, H}}, 1, 0, 1, &ca};
  vkCmdBeginRendering(cb1, &ri); vkCmdBindPipeline(cb1, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
  struct { int it; float t; } pc = {iters, 0.5f}; vkCmdPushConstants(cb1, pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8, &pc); vkCmdDraw(cb1, 3, 1, 0, 0); vkCmdEndRendering(cb1); VK(vkEndCommandBuffer(cb1));
  VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VkFence fe; VK(vkCreateFence(dev, &fi, 0, &fe));
  VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &cb1};
  for (int i = 0; i < 3; i++) { VK(vkQueueSubmit(gq, 1, &si, fe)); VK(vkWaitForFences(dev, 1, &fe, 1, ~0ull)); VK(vkResetFences(dev, 1, &fe)); }
  wait_until(epoch);
  uint64_t t0 = now_ns(), end = t0 + (uint64_t)(secs * 1e9); long frames = 0; size_t cap = 1 << 20; double *lat = malloc(cap * 8);
  while (now_ns() < end && frames < (long)cap) { uint64_t a = now_ns(); VK(vkQueueSubmit(gq, 1, &si, fe)); VK(vkWaitForFences(dev, 1, &fe, 1, ~0ull)); VK(vkResetFences(dev, 1, &fe)); lat[frames++] = (now_ns() - a) / 1e3; }
  double el = (now_ns() - t0) / 1e9, sum = 0, mx = 0; for (long i = 0; i < frames; i++) { sum += lat[i]; if (lat[i] > mx) mx = lat[i]; }
  printf("RESULT %s vk-gfx %dx%d iters=%d frames_per_s=%.1f lat_mean_us=%.0f lat_max_us=%.0f\n", tag, W, H, iters, frames / el, sum / frames, mx); fflush(stdout);
  return 0;
}

// ------------------------------------------------------------------ heartbeat
#define CAP 4096
static void *hb_thread(void *arg) {
  int cubin = !strcmp(hbmode, "cubin");
  VkDeviceSize sz = (VkDeviceSize)HBWG * (CAP * 8 + 32);
  VkBuffer db, hbuf; VkDeviceMemory dm, hm;
  mkbuf(sz, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &db, &dm);
  mkbuf(sz, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &hbuf, &hm);
  VkBufferDeviceAddressInfo ba = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, 0, db}; uint64_t base = vkGetBufferDeviceAddress(dev, &ba);
  uint64_t gaps_addr = base + (uint64_t)HBWG * 32, meta_addr = base;   // meta: HBWG*4 u64 at start, then gaps
  uint64_t dur = (uint64_t)(secs * 1e9), thr = 100000; uint32_t cap = CAP;
  VkCommandPoolCreateInfo pci = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, 0, 0, hb_qf}; VkCommandPool pool; VK(vkCreateCommandPool(dev, &pci, 0, &pool));
  VkCommandBufferAllocateInfo cai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, 0, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1}; VkCommandBuffer cb; VK(vkAllocateCommandBuffers(dev, &cai, &cb));
  VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; VK(vkBeginCommandBuffer(cb, &bi));
  VkMemoryBarrier mb1 = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
  VkMemoryBarrier mb2 = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT};
  vkCmdFillBuffer(cb, db, 0, sz, 0);
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb1, 0, 0, 0, 0);
  if (!cubin) {
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 40}; VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 0, 0, 1, &pr}; VkPipelineLayout pl; VK(vkCreatePipelineLayout(dev, &li, 0, &pl));
    VkComputePipelineCreateInfo cp = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, 0, 0, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_COMPUTE_BIT, mkshader("hb.comp.spv"), "main"}, pl}; VkPipeline pipe; VK(vkCreateComputePipelines(dev, 0, 1, &cp, 0, &pipe));
    struct { uint64_t dur, thr, gaps, meta; uint32_t cap; } pc = {dur, thr, gaps_addr, meta_addr, cap};
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe); vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 40, &pc); vkCmdDispatch(cb, HBWG, 1, 1);
  } else {
    PFN_vkCreateCuModuleNVX cm = (PFN_vkCreateCuModuleNVX)vkGetDeviceProcAddr(dev, "vkCreateCuModuleNVX");
    PFN_vkCreateCuFunctionNVX cf = (PFN_vkCreateCuFunctionNVX)vkGetDeviceProcAddr(dev, "vkCreateCuFunctionNVX");
    PFN_vkCmdCuLaunchKernelNVX lk = (PFN_vkCmdCuLaunchKernelNVX)vkGetDeviceProcAddr(dev, "vkCmdCuLaunchKernelNVX");
    if (!cm || !cf || !lk) { fprintf(stderr, "NVX entry points missing\n"); exit(3); }
    size_t n; void *cubin_data = readfile(getenv("HB_CUBIN") ? getenv("HB_CUBIN") : "hbk.cubin", &n);
    VkCuModuleCreateInfoNVX mi = {VK_STRUCTURE_TYPE_CU_MODULE_CREATE_INFO_NVX, 0, n, cubin_data}; VkCuModuleNVX mod; VK(cm(dev, &mi, 0, &mod));
    VkCuFunctionCreateInfoNVX fi = {VK_STRUCTURE_TYPE_CU_FUNCTION_CREATE_INFO_NVX, 0, mod, "hb_nvx"}; VkCuFunctionNVX fn; VK(cf(dev, &fi, 0, &fn));
    const void *params[5] = {&dur, &thr, &gaps_addr, &meta_addr, &cap};
    VkCuLaunchInfoNVX li = {VK_STRUCTURE_TYPE_CU_LAUNCH_INFO_NVX, 0, fn, HBWG, 1, 1, 32, 1, 1, 0, 5, params, 0, 0};
    lk(cb, &li);
  }
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb2, 0, 0, 0, 0);
  VkBufferCopy cr = {0, 0, sz}; vkCmdCopyBuffer(cb, db, hbuf, 1, &cr); VK(vkEndCommandBuffer(cb));
  VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; VkFence fe; VK(vkCreateFence(dev, &fi, 0, &fe));
  VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, 0, 0, 0, 1, &cb};
  wait_until(epoch);
  VK(vkQueueSubmit(hq, 1, &si, fe)); VK(vkWaitForFences(dev, 1, &fe, 1, ~0ull));
  uint64_t *m; VK(vkMapMemory(dev, hm, 0, sz, 0, (void **)&m));
  uint64_t *gaps = m + HBWG * 4; uint64_t all[HBWG * CAP]; size_t na = 0, ng = 0; double sf = 0; uint64_t iters_tot = 0;
  for (int w = 0; w < HBWG; w++) { uint64_t n = m[w * 4 + 3]; ng += n; sf += (double)m[w * 4 + 0] / (double)(m[w * 4 + 1] ? m[w * 4 + 1] : 1); iters_tot += m[w * 4 + 2]; for (uint64_t i = 0; i < n && i < CAP; i++) all[na++] = gaps[w * CAP + i]; }
  qsort(all, na, 8, cmpu64);
  printf("RESULT %s vk-hb-%s qf=%d q=%d wg=%d gaps=%zu stalled_frac=%.4f max_gap_us=%.0f median_gap_us=%.0f loop_iters=%llu\n", tag, hbmode, hb_qf, hb_q, HBWG, ng, sf / HBWG, na ? all[na - 1] / 1e3 : 0.0, na ? all[na / 2] / 1e3 : 0.0, (unsigned long long)iters_tot);
  fflush(stdout); return 0;
}

int main(int argc, char **argv) {
  // vkbench secs epoch tag gfx(0|1) hbmode(none|spv|cubin) hbqf hbq [gfxqf gfxq] [iters=N]
  if (argc < 8) { fprintf(stderr, "usage\n"); return 1; }
  secs = atof(argv[1]); epoch = strtoull(argv[2], 0, 10); tag = argv[3]; do_gfx = atoi(argv[4]); hbmode = argv[5]; hb_qf = atoi(argv[6]); hb_q = atoi(argv[7]);
  for (int i = 8; i < argc; i++) { int v; if (sscanf(argv[i], "iters=%d", &v) == 1) iters = v; else if (sscanf(argv[i], "gfxqf=%d", &v) == 1) gfx_qf = v; else if (sscanf(argv[i], "gfxq=%d", &v) == 1) gfx_q = v; else if (sscanf(argv[i], "wg=%d", &v) == 1) HBWG = v; }
  VkApplicationInfo ai = {VK_STRUCTURE_TYPE_APPLICATION_INFO, 0, "vkb", 1, "x", 1, VK_API_VERSION_1_3}; VkInstanceCreateInfo ci = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, 0, 0, &ai}; VkInstance in; VK(vkCreateInstance(&ci, 0, &in));
  uint32_t n = 0; vkEnumeratePhysicalDevices(in, &n, 0); VkPhysicalDevice ds[16]; vkEnumeratePhysicalDevices(in, &n, ds); pd = 0;
  for (uint32_t i = 0; i < n; i++) { VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(ds[i], &p); if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) { pd = ds[i]; fprintf(stderr, "using %s\n", p.deviceName); break; } }
  if (!pd) { fprintf(stderr, "no discrete GPU\n"); return 3; }
  vkGetPhysicalDeviceMemoryProperties(pd, &mp);
  float prio[4] = {1, 1, 1, 1}; VkDeviceQueueCreateInfo qi[2]; int nq = 0;
  // queue counts: family gfx_qf needs gfx_q+1 queues; hb family needs hb_q+1
  int need[8] = {0}; if (do_gfx) need[gfx_qf] = gfx_q + 1; if (strcmp(hbmode, "none")) { if (need[hb_qf] < hb_q + 1) need[hb_qf] = hb_q + 1; }
  for (int f = 0; f < 8; f++) if (need[f]) { qi[nq++] = (VkDeviceQueueCreateInfo){VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, 0, 0, f, need[f], prio}; }
  VkPhysicalDeviceShaderClockFeaturesKHR clk = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_CLOCK_FEATURES_KHR, 0, 1, 1};
  VkPhysicalDeviceVulkan13Features f13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, &clk, 0}; f13.dynamicRendering = 1;
  VkPhysicalDeviceVulkan12Features f12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &f13}; f12.bufferDeviceAddress = 1; f12.shaderInt8 = 0;
  VkPhysicalDeviceFeatures2 f2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f12}; f2.features.shaderInt64 = 1;
  const char *ext[] = {"VK_KHR_shader_clock", "VK_NVX_binary_import"}; int next = !strcmp(hbmode, "cubin") ? 2 : 1;
  VkDeviceCreateInfo di = {VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f2, 0, nq, qi, 0, 0, next, ext}; VK(vkCreateDevice(pd, &di, 0, &dev));
  if (do_gfx) vkGetDeviceQueue(dev, gfx_qf, gfx_q, &gq);
  if (strcmp(hbmode, "none")) vkGetDeviceQueue(dev, hb_qf, hb_q, &hq);
  pthread_t a, b; int ha = 0, hb = 0;
  if (do_gfx) { pthread_create(&a, 0, gfx_thread, 0); ha = 1; }
  if (strcmp(hbmode, "none")) { pthread_create(&b, 0, hb_thread, 0); hb = 1; }
  if (ha) pthread_join(a, 0); if (hb) pthread_join(b, 0);
  return 0;
}
