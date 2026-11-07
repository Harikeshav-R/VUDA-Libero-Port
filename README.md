# VUDA–OpenGL/LIBERO Research

Research into simultaneous native EGL/OpenGL rendering and CUDA model computation on one NVIDIA GPU, using VUDA's design as a starting point for LIBERO.

**Target Environment:** The permanent research environment and host lab for this project is **EPFL**. All exploration, allocations, and preliminary setup on Ohio Supercomputer Center (OSC) clusters (Ascend, Cardinal, Pitzer) are strictly **temporary preliminary testbeds** while awaiting EPFL GPU access.

**Current state:** Gates 1, 2, 3, and 4 Passed; Gate 6 Partially Verified. Native C++/CUDA/EGL benchmark and profiling probes (`src/probe/vuda_native_probe`) executed on an NVIDIA A100-PCIE-40GB under Slurm jobs `8374921` (`EXP-002`) and `8375678` (`EXP-003`). Microsecond Nsight Systems hardware traces confirm that standard drivers serialize OpenGL and CUDA via engine preemption (~18× `glClear` duration inflation), proving the necessity of TSG unification or spatial partitioning controls. Zero-copy CUDA-OpenGL renderbuffer mapping was also verified without host roundtrips.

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
    exp003-profile-results.md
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

Under Slurm job `8375678` with `--gres=nsight`, hardware timeline profiling (`EXP-003`) captured microsecond execution traces with NVIDIA Nsight Systems `2024.7.1.84`:
- **Hardware Preemption Fingerprint:** In solo mode, `glClear` executes in ~34 μs. In concurrent mode, `glClear` duration is stretched **18.4×** to ~608 μs.
- **Encapsulation of Compute Kernels:** The 608 μs `glClear` window encapsulates the 26.6 μs `compute_workload_kernel` execution, proving the GPU graphics pipeline is preempted and suspended while compute runs.
- **VUDA Validation:** Validates the core thesis that unmodified Linux drivers enforce time-slicing across graphics and compute via separate TSGs, precluding spatial sharing without TSG parenting or partition controls.

Detailed hardware traces and analysis are documented in [the sanitized EXP-003 profile results](evidence/public/exp003-profile-results.md).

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
