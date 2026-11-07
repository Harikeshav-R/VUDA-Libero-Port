# VUDA–OpenGL/LIBERO Research

Research into simultaneous native EGL/OpenGL rendering and CUDA model computation on one NVIDIA GPU, using VUDA's design as a starting point for LIBERO.

**Target Environment:** The permanent research environment and host lab for this project is **EPFL**. All exploration, allocations, and preliminary setup on Ohio Supercomputer Center (OSC) clusters (Ascend, Cardinal, Pitzer) are strictly **temporary preliminary testbeds** while awaiting EPFL GPU access.

**Current state:** Gates 1, 2, and 3 Passed. Native C++/CUDA/EGL benchmark probe (`src/probe/vuda_native_probe`) executed on an NVIDIA A100-PCIE-40GB under Slurm job `8374921`. Empirically verified rendering correctness, compute correctness, and zero-copy CUDA-OpenGL renderbuffer mapping. Quantified a 6.7× serialization penalty under serial context switching and a 2.5× throughput speedup under multi-threaded concurrent submission, while demonstrating standard driver TSG time-slicing.

## Start here

- [Current status and next steps](research/STATUS.md)
- [Research ledger: sources, findings, decisions, questions, experiments](research/RESEARCH_LOG.md)
- [OSC setup and operating commands](docs/OSC_RUNBOOK.md)
- [Agent context and working instructions](AGENTS.md)
- [Sanitized Ascend inventory and CUDA toolchain evidence](evidence/public/ascend-inventory.md)
- [Evidence provenance and publication boundaries](evidence/PROVENANCE.md)

## Public layout

```text
AGENTS.md
README.md
docs/
  OSC_RUNBOOK.md
evidence/
  PROVENANCE.md
  PUBLIC_SHA256SUMS
  public/
    ascend-inventory.md
    exp002-probe-results.md
src/
  probe/
    CMakeLists.txt
    Makefile
    main.cpp
    egl_renderer.h
    egl_renderer.cpp
    cuda_compute.h
    cuda_compute.cu
    benchmark_runner.h
    benchmark_runner.cpp
research/
  STATUS.md
  RESEARCH_LOG.md
  reference/
    VUDA_OPENGL_LIBERO_PLAN.md
    VUDA_SESSION_NOTES.md
    SAVE_RESEARCH_ARTIFACTS_PLAN.md
scripts/
  pitzer-diagnostics.sh
```

Public research references are labeled derivatives of the original research/export records. They retain source findings and citations while omitting private attachments and workstation paths. Current status and the ledger supersede historical session status.

## Latest evidence

Under Slurm job `8374921` on the OSC Ascend temporary testbed (node `NODE_A`, NVIDIA A100-PCIE-40GB, driver `580.95.05`, CUDA `12.8.1`), the standalone native probe (`EXP-002`) established:
- **Solo EGL Render (128×128 RGBA8):** 20.04 ms (40.0 μs mean, 24,950.7 fps). Output verified via `glReadPixels`.
- **Solo CUDA Compute:** 14.27 ms (28.5 μs mean, 35,028.1 ips). Numerical accuracy verified on host CPU.
- **Serial Interleaved (Render → Compute):** 230.38 ms (460.7 μs mean, 2,170.4 pairs/s), revealing a severe ~6.7× context-switching penalty.
- **Concurrent Multi-Threaded:** 92.27 ms (163.5 μs mean, 5,419.0 pairs/s), yielding a **2.497× speedup** over serial interleaved execution.
- **Zero-Copy Interoperability:** `cudaGraphicsGLRegisterImage` and `cudaGraphicsMapResources` mapped FBO renderbuffers directly to CUDA array pointers without host CPU readbacks.
- **Driver TSG Time-Slicing:** Concurrent wall-clock time was 0.372× of the theoretical unswitched sum (34.31 ms), proving that standard driver scheduling time-slices graphics and compute via separate TSGs rather than sharing SMs spatially.

Detailed findings are documented in [the sanitized EXP-002 results](evidence/public/exp002-probe-results.md).

## Public preservation checks

Run from the repository root:

```bash
shasum -a 256 -c evidence/PUBLIC_SHA256SUMS
bash -n scripts/pitzer-diagnostics.sh
```

These checks validate published derivatives and shell syntax, not GPU functionality. No application build or GPU test suite exists yet.

## Private originals

The original workspace retains raw OSC captures, mentor screenshots, an export ZIP, and the supplied coursework notebook. They are intentionally excluded from this public repository through `.gitignore`:

- `research/archive/`
- `evidence/osc/`
- `evidence/reference/`
- `evidence/SHA256SUMS`

A fresh clone will not contain those originals. Public findings are available through the sanitized evidence summary and research references. New captures require privacy review before publication; preserve originals privately and publish reviewed derivatives only.
