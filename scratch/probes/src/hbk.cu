// Same heartbeat as the Vulkan compute shader, as a CUDA kernel destined for vkCmdCuLaunchKernelNVX.
__device__ __forceinline__ unsigned long long gtimer() { unsigned long long t; asm volatile("mov.u64 %0, %%globaltimer;" : "=l"(t)); return t; }
extern "C" __global__ void hb_nvx(unsigned long long dur, unsigned long long thr, unsigned long long *gaps, unsigned long long *meta, unsigned cap) {
  if (threadIdx.x) return;
  unsigned wg = blockIdx.x; unsigned long long t0 = gtimer(), prev = t0, now = t0, stalled = 0, iters = 0; unsigned n = 0; unsigned base = wg * cap;
  while ((now = gtimer()) - t0 < dur) {
    unsigned long long d = now - prev;
    if (d > thr) { if (n < cap) gaps[base + n] = d; n++; stalled += d; }
    prev = now; iters++;
  }
  meta[wg * 4 + 0] = stalled; meta[wg * 4 + 1] = now - t0; meta[wg * 4 + 2] = iters; meta[wg * 4 + 3] = n;
}
