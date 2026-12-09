# EPFL permission request (unsent draft)

Status: **draft, not sent.** Address it to the mentor and the EPFL host administrators. Fill the bracketed fields. Do not include private identifiers in this public file.

Purpose: root on the lab server removes a technical blocker, but does not by itself define what GPU-level experiments are acceptable on that machine. Separate the three stages so each can be approved, deferred, or refused on its own.

---

**Subject:** Review request: NVIDIA GPU scheduling experiments on the lab A100 server

Hello [mentor / admin names],

I will start work on the lab A100 server after December 12. Before I do, I want to confirm what is acceptable on that machine. The research question is whether native OpenGL rendering and CUDA computation can run at the same time on one GPU (spatial sharing) instead of time-slicing. On an OSC A100 I measured time-slicing under standard APIs: roughly 32,000 context switches per 2 s and about 12× latency inflation when both run together. VUDA v2 (https://arxiv.org/html/2605.01352v2) avoids this by redirecting CUDA channels into the graphics timeslice group, which needs root.

I plan three stages and ask for a separate answer to each.

**Stage 1: standard-API work (no driver-level access).**
- Run a native EGL/OpenGL and CUDA probe, read-only inventory commands, and Nsight Systems profiling with GPU context-switch and metrics collection.
- Needs: one GPU, a normal user account, and knowledge of whether DCGM or another profiler client runs on the host.

**Stage 2: non-mutating observation of my own processes.**
- A user-space `LD_PRELOAD` library logs the allocation and ioctl calls that my own OpenGL and CUDA processes make to the NVIDIA driver, forwarding every call unchanged.
- It touches only processes I start.

**Stage 3: channel and mapping mutation (needs root).**
- A VUDA-style user-space shim duplicates the graphics timeslice group object into the CUDA client, redirects selected CUDA channel/subcontext parents into it, preserves CUDA data address spaces, and arranges shared graphics control mappings. This issues privileged ioctls against `/dev/nvidia*` from my test process only.
- A later optional step submits undocumented SCG mode/TPC-quota commands through a shadow channel.
- Risks: a malformed request can fault the GPU (Xid) or hang the driver, which may need a GPU reset or host reboot, and may affect other users of the same GPU or host.

**What I will not do** without separate written approval: install or change drivers or firmware, load/unload kernel modules, reset GPUs, change MIG, clocks, MPS, persistence, DCGM, or other services, or touch a GPU or process I do not own.

**Questions:**
1. Which stages are approved, and under which conditions?
2. Is the server shared? Which GPU is mine, and may the other GPU be used by someone else while I run stage 3?
3. Is it bare metal or a VM? Which driver release is installed, and is the open or the proprietary kernel module loaded? (I can also read this myself on login.)
4. Who can reboot or power-cycle the host if the GPU hangs, and how can I reach them quickly? Is there console/IPMI access?
5. Is DCGM or any other profiling client running, and may Nsight collect GPU context-switch and metric data?
6. Do you want a fixed time window, a dedicated GPU, or a notice before stage 3 runs?
7. Which abort conditions do you want me to apply (for example: any Xid in `dmesg`, unexpected output from another user's process, unresponsive `nvidia-smi`)?

I will stop and report if I see an unexplained allocation class, an unsupported status, a device mismatch, or any Xid/fault, and I will record raw logs for every run.

Thank you,
[name]

---

## Notes for sender

- Evidence for the 12× and 32,000-switch figures: [EXP-009 report](../evidence/public/exp009-controlled-scheduling.md). These are from OSC and do not transfer to the EPFL host.
- The author's code is not released as of 2026-12-08. Stage 3 also needs either that code or a reviewed independent design; see [Gate 5 assessment](../research/GATE5_ASSESSMENT.md).
- The OSC counterpart of this request is the [unsent OSC inquiry](../research/GATE5_ASSESSMENT.md#unsent-support-inquiry). No site approval is on record for either site.
