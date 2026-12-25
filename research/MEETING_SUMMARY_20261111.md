# VUDA / LIBERO Research Summary & Meeting Copilot Reference

*Meeting with Haodong Zheng — Wednesday, November 11, 2026*

---

## 1. Executive Summary (The 30-Second Pitch)

- **The Goal:** Enable native EGL/OpenGL rendering (LIBERO/MuJoCo) and CUDA model computation to run **simultaneously via spatial sharing** on a single NVIDIA GPU, rather than time-sharing.
- **Where we are today:**
  - **Gate 4 is conclusively closed with a negative result for standard runtime APIs:** Under standard NVIDIA drivers, OpenGL and CUDA do **not** run concurrently. We proved this empirically on an A100 GPU (EXP-009, 60-cell matrix + 12 Nsight profiles). Concurrent execution causes a **~12x latency inflation** (~27 μs GL / ~10.6 μs CUDA → ~326–337 μs) and triggers **~32,000 GPU context switches per 2 seconds**.
  - **The Root Cause:** The NVIDIA driver assigns OpenGL and CUDA to separate Timeslice Groups (TSGs). The single 3D/Compute hardware engine time-slices between them sequentially.
  - **The Solution (VUDA v2):** Requires driver-level TSG unification via an `LD_PRELOAD` interposer that intercepts kernel-mode driver (KMD) `ioctl()` calls, duplicates the graphics TSG, and reparents CUDA channels into it.
  - **Author Guidance & Breakthrough:** First author Bin Xu (SJTU IPADS) confirmed that: (1) an anonymized code release is coming soon; (2) OpenGL and Vulkan share lower-level user-mode driver (UMD) dispatch paths, and he is actively validating native OpenGL support for the release; (3) the approach requires **root/admin access** for KMD `ioctl()` calls.
  - **Next Step:** Haodong confirmed an **EPFL server with 2x A100 GPUs and root access (`sudo su`) via EPFL VPN**, available next week. This bypasses the multi-tenant privilege blocker on OSC.

---

## 2. Answers to Haodong's 3 Key Questions

### Question 1: Why can't rendering and CUDA run simultaneously right now? What is the root cause?
- **Empirical Proof (EXP-009 on A100, 60-cell matrix):**
  - **Solo baselines:** GL render executes at 30,470.8 ops/s (**p50: 26.9 μs**); CUDA arithmetic executes at 93,636.9 ops/s (**p50: 10.6 μs** for 1024 elements).
  - **Concurrent execution:** Both render and compute latencies inflate by **~12x to ~326–337 μs** (p50). Throughputs collapse to ~3,024 ops/s (render) and ~4,160 ops/s (compute).
  - **Thread vs. Process isolation:** Thread and separate OS process topologies behave identically (~3,024 vs. 3,025 ops/s), proving the bottleneck is **GPU hardware scheduling**, not host IPC or CPU affinity.
- **Hardware Mechanism:**
  - Nsight Systems timeline profiles captured **27,000 to 33,000 GPU hardware context switch events** (`RESTORE_START` / `SAVE_END`) in every 2-second concurrent measurement window (compared to 2–4 switches in solo runs).
  - The proprietary NVIDIA driver puts OpenGL and CUDA into distinct **Timeslice Groups (TSGs)**. The GPU engine enforces coarse-grained mutual preemption between TSGs on the hardware runlist.

### Question 2: What is VUDA's solution, how is it implemented, and which modules are modified?
- **Architecture (VUDA v2):**
  - **No OS kernel patch required:** Unlike VUDA v1 (which patched the KMD page tables), v2 operates in user space via an `LD_PRELOAD` interposer library.
  - **TSG Duplication & Channel Reparenting:** When CUDA initializes, the interposer intercepts `ioctl()` calls (`NV_ESC_RM_ALLOC` / `NVOS21_PARAMETERS`), duplicates the active graphics TSG object into the CUDA client, and points CUDA channel/subcontext parents to the graphics TSG handle.
  - **Shared Control Mappings:** CUDA’s data Virtual Address Space (VAS) is preserved, but graphics control buffers are mapped into CUDA’s address space to avoid GPU page faults.
  - **Fine-Grained Partitioning:** A dedicated shadow channel injects undocumented **Simultaneous Compute and Graphics (SCG)** command packets to enforce TPC quotas between graphics and compute.

### Question 3: Can we adapt this to LIBERO (OpenGL)? What adaptations and hardware are needed?
- **OpenGL Feasibility:**
  - In our correspondence with first author **Bin Xu (SJTU IPADS)**, he clarified that OpenGL and Vulkan share most of the lower-level dispatch pipeline in the NVIDIA User-Mode Driver (UMD).
  - The author is **personally validating native OpenGL support** to include directly in the upcoming public release.
- **Privilege Requirements (Root):**
  - The interposer requires **administrator (root) privileges** to issue the privileged KMD `ioctl()` calls.
  - On unprivileged multi-tenant clusters (OSC), this is impossible. On dedicated bare-metal or root-enabled servers (**EPFL**), it is fully viable.
- **Hardware Recommendations:**
  - **H100 is NOT recommended:** Datacenter compute accelerators have stripped-down graphics rendering pipelines and lack full rasterization hardware. Hopper/Blackwell also have SCG resource partitioning caveats.
  - **A100:** Suitable for pipeline bringup and basic TSG unification (as agreed with Haodong).
  - **Recommended production hardware:** **RTX 4090** or **RTX 6000 Ada** (Ada Lovelace architecture with full graphics + compute SM pipelines).

---

## 3. Experimental Progression (What We Have Tested)

| Experiment | Platform / Hardware | Core Objective | Key Finding / Outcome |
| :--- | :--- | :--- | :--- |
| **EXP-001** | OSC Ascend (A100) | Toolchain & environment discovery | Mapped driver `580.95.05`, CUDA `12.8.1`, EGL headless support. Redacted course credentials. |
| **EXP-002** | OSC Ascend (A100) | Native synthetic probe baseline | Solo render: 20 ms; solo compute: 14 ms; serial: 230 ms; concurrent: 92 ms. Verified `cudaGraphicsMapResources` interop mapping. |
| **EXP-003** | OSC Ascend (A100) | Initial Nsight profiling smoke | Showed CUDA kernel timestamps inside GL batch intervals. Offline audit proved GL batches use `glQueryCounter()` and context switches were disabled in config. |
| **EXP-006** | OSC Ascend (A100) | Profiler toolchain alignment | Located Nsight `2025.6.3.541` in `cuda/13.2.1` while preserving `12.8.1` runtime. Verified `ga100` metric set and GPU context switch capture support. |
| **EXP-007** | OSC Ascend (A100) | Corrected standard-API profiling | First trace with GPU switch events captured. Disjoint `RESTORE_START`/`SAVE_END` brackets observed, but lacked per-iteration correctness and matched controls. |
| **EXP-008** | OSC Ascend (A100) | Error rejection & latency split | Built fault-injection harness (8/8 rejections passed). Split concurrent EGL and CUDA latency reporting. Identified need for equal-duration windows. |
| **EXP-009** | OSC Ascend (A100, Job `8401856`) | Full controlled scheduling matrix | **Conclusive Gate 4 milestone:** 60/60 cells verified via binary timestamp replay (`EXP9TS01_LE`, 15s window, 5s warmup). 12 Nsight profiles verified. Proved ~32k context switches and 12x latency inflation. |

---

## 4. Key Performance Data from EXP-009 (Cheat Sheet)

*All numbers are medians across 5 independent repetitions on an A100 GPU (128×128 RGBA8 rendering, intensity 100):*

| Workload Configuration | Worker Role | Throughput (ops/s) | p50 Latency (μs) | p95 Latency (μs) | GPU Switches / 2s |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Solo Render (1024 elem)** | Render | **30,470.8** | **26.9** | 30.3 | 2 |
| **Solo Compute (1024 elem)** | Compute | **93,636.9** | **10.6** | 11.0 | 4 |
| **Serial Alternating (Threads)**| Render / Compute | 2,830.5 / 2,830.5 | 178.1 / 168.6 | 180.7 / 169.9 | 29,968 |
| | *Serial Pairs* | *42,457.0 pairs* | *347.1* | *350.3* | — |
| **Concurrent Threads (1024 elem)**| Render / Compute | 3,023.8 / 4,160.9 | **326.6 / 326.2** | 327.9 / 327.7 | **32,744** |
| **Concurrent Processes (1024 elem)**| Render / Compute | 3,025.1 / 4,131.7 | **326.6 / 326.1** | 327.9 / 327.8 | **32,868** |
| **Solo Compute (262k elem)** | Compute | **47,044.3** | **21.1** | 21.5 | 4 |
| **Concurrent Threads (262k elem)**| Render / Compute | 2,931.7 / 3,484.4 | **337.0 / 336.9** | 338.4 / 338.3 | **31,820** |
| **Concurrent Processes (262k elem)**| Render / Compute | 2,932.1 / 3,474.7 | **337.1 / 336.9** | 338.5 / 338.4 | **32,152** |

---

## 5. Status of the Evidence Gates

- **Gate 1 (Problem Formulation & Literature):** **PASSED.** Identified TSG time-slicing mechanism; author correspondence established.
- **Gate 2 (Environment Discovery):** **PASSED.** OSC baseline verified; EPFL 2x A100 server confirmed.
- **Gate 3 (Independent Native Baselines):** **PASSED.** Headless EGL and CUDA arithmetic baselines established.
- **Gate 4 (Standard-API Co-execution Profiling):** **PASSED (Conclusive Negative Result).** Standard APIs strictly time-slice; spatial sharing impossible without driver-level TSG unification.
- **Gate 5 (TSG Duplication & Redirection):** **READY TO EXECUTE AT EPFL.** Blocked on OSC due to root restrictions; unblocked on EPFL 2x A100 server with `sudo su`.
- **Gate 6 (LIBERO Observation Pipeline & Interop):** **PARTIAL.** Buffer registration and `cudaArray_t` mapping verified. Zero-copy PyTorch tensor handoff and MuJoCo integration are next.
- **Gate 7 (End-to-End Inference/Training):** **PENDING.** Requires policy model/checkpoint and evaluation schedule.

---

## 6. Meeting Strategy & Talking Points with Haodong

1. **Acknowledge and thank him for the EPFL server access:**
   - Confirm you are sending your passport scan for the EPFL VPN setup.
   - Confirm you will begin runs next week after his OSDI paper deadlines.
2. **Present the EXP-009 findings confidently:**
   - Mention that we answered his question #1 decisively: standard APIs cannot achieve spatial sharing due to driver TSG preemption (~32k switches / 2s, 12x latency inflation).
   - This validates the mentor’s intuition: we *must* pursue driver-level redirection (Gate 5).
3. **Present the author correspondence (Bin Xu):**
   - Share that the first author responded and confirmed OpenGL shares the lower-level UMD path with Vulkan and is being tested for their upcoming public release.
   - Explain why having root access on EPFL’s 2x A100 server is a game-changer: the author confirmed `ioctl()` calls to KMD require root access, which was why we couldn't do it on OSC.
4. **Agree on the hardware roadmap:**
   - Agree with Haodong’s pragmatic approach: use the EPFL 2x A100 server first to establish the channel redirection workflow and get the pipeline running.
   - Keep RTX 4090 / RTX 6000 Ada as the downstream target for final benchmark evaluations if graphics performance becomes a bottleneck.
