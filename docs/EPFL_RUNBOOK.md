# EPFL Host Lab Runbook (pre-arrival draft)

Permanent target environment for VUDA-Libero-Port. This runbook is **prepared before access**. No command here has been executed on the EPFL host; commands carried over from [OSC_RUNBOOK.md](OSC_RUNBOOK.md) were exercised on OSC Ascend only. Mark each step verified in the research log after it runs on the EPFL machine.

## 1. What is known and unknown

| Item | Status | Source |
| --- | --- | --- |
| Two A100 GPUs in one server | User report (mentor, meeting 2026-11-11) | `research/MEETING_SUMMARY_20261111.md` |
| Root via `sudo su`, reached through EPFL VPN | User report (mentor) | same |
| Access starts after December 12, 2026 (after OSDI) | User report (mentor) | conversation 2026-12-08 |
| A100 memory size, PCIe vs SXM, NVLink | Unknown | collector output |
| Driver version, open vs proprietary kernel module | Unknown | collector: `modinfo nvidia`, `/proc/driver/nvidia/version` |
| Bare metal vs VM | Unknown | collector: `systemd-detect-virt`, `lscpu` |
| Other users on the host | Unknown | collector: compute apps, `who` |
| Reset/reboot authority and recovery path | Unknown | ask admins (see [permission request](EPFL_PERMISSION_REQUEST.md)) |
| Slurm or other scheduler | Unknown, assumed none | collector |

Hardware roadmap from the mentor: A100 first for pipeline bring-up and TSG unification. RTX 4090 or RTX 6000 Ada remain the later production target. VUDA's first author expects basic sharing on broad architectures; fine-grained SCG partitioning may not work on Hopper/Blackwell. A100 results do not transfer to Ada without a rerun.

## 2. Root changes the safety model, not the approval model

Root removes the technical blocker that made Gate 5 infeasible on OSC. It does not settle permission. Keep these project precautions on EPFL:

1. Run the collector, builds, probe, and analysis as the **normal user**. Use root only for a specifically approved operation.
2. No driver install or upgrade, kernel module load/unload, GPU reset (`nvidia-smi -r`), MIG or clock changes, MPS/DCGM/persistence-daemon changes, or service restarts without written approval for that operation.
3. No channel-mutating interposer or raw RM ioctl until the [permission request](EPFL_PERMISSION_REQUEST.md) is answered and the [Gate 5 stop criteria](../research/GATE5_ASSESSMENT.md#4-next-executable-stages-and-stop-criteria) are satisfied.
4. Confirm who may reboot the host and who may power-cycle it before any mutating experiment. A hung GPU after an Xid fault may need a host reboot.
5. Treat the second GPU as someone else's until the collector shows it idle and the admins confirm it is yours.

## 3. First session, in order

All paths are relative to a clone of this repository on the EPFL host.

### 3.1 Identify the host

```bash
hostname -f
id
```

Record both in the private evidence folder (§6), not in public notes.

### 3.2 Collect the inventory

```bash
mkdir -p evidence/epfl
set -o pipefail
VUDA_HOST_MODE=standalone bash scripts/pitzer-diagnostics.sh 2>&1 \
  | tee "evidence/epfl/system-info-$(date -u +%Y%m%dT%H%M%SZ).txt"
```

The collector is read-only. `VUDA_HOST_MODE=standalone` is the explicit opt-in that replaces the Slurm allocation guard, so run it only on a host you are authorized to use. Read the "Host privilege, kernel, and service state" section first: driver and module variant, other GPU processes, services, virtualization.

### 3.3 Select one GPU by UUID

The probe's identity guard (`src/probe/device_identity_guard.cpp`) **requires exactly one CUDA-visible device** and ordinal 0. On a two-GPU host without a mask it refuses and prints `Allocated grant must expose exactly 1 CUDA-visible device; observed 2`. That is fail-closed by design; do not remove it. Mask to one GPU:

```bash
export CUDA_DEVICE_ORDER=PCI_BUS_ID
nvidia-smi --query-gpu=index,uuid,pci.bus_id --format=csv
export CUDA_VISIBLE_DEVICES=GPU-<uuid-of-the-GPU-you-were-assigned>
```

Write an identity file the guard and orchestrator can read (the guard checks that both the CUDA UUID and PCI bus ID appear in the file; the orchestrator parses it as JSON):

```bash
IDX=<nvidia-smi index of the same GPU>
nvidia-smi --query-gpu=uuid,pci.bus_id --format=csv,noheader -i "$IDX" \
  | awk -F', ' '{printf "{\"uuid\":\"%s\",\"pci_bus_id\":\"%s\"}\n",$1,$2}' > evidence/epfl/identity.json
export EXP009_IDENTITY_FILE="$PWD/evidence/epfl/identity.json"
```

Observed on OSC (job `8953099`, a node with two A100-PCIE-40GB, driver `580.95.05`, toolkit `12.8.1`, Slurm exposing both GPUs): with no mask the probe refused with `Allocated grant must expose exactly 1 CUDA-visible device; observed 2`; masking by UUID to either GPU plus a matching identity file passed the guard, EGL selected the masked GPU (`Matched EGL Device 1 with target CUDA device 0` for the second GPU), and a 2 s solo-render run produced a valid report; masking GPU 1 with GPU 0's identity file was refused (`EXP009_IDENTITY_FILE does not match CUDA UUID`). This covers that driver and node type only. If EPFL's stack differs and EGL ignores the mask, the guard's UUID comparison fails closed with `Physical device identity mismatch`. Treat that as a finding about device selection, not a reason to weaken the guard. Do not equate `nvidia-smi` indices, CUDA ordinals, EGL indices, and `/dev/nvidia*` minors.

### 3.4 Build the probe

```bash
module list 2>/dev/null; command -v nvcc || ls -d /usr/local/cuda*
cd src/probe
make CUDA_HOME=/usr/local/cuda CUDA_ARCH=sm_80      # A100
# Ada: CUDA_ARCH=sm_89. Confirm with: nvidia-smi --query-gpu=compute_cap --format=csv
```

Or with CMake: `cmake -S src/probe -B build -DCMAKE_CUDA_ARCHITECTURES=80 && cmake --build build`. Adjust `CUDA_HOME` to the actual toolkit; it is unknown until the collector runs. If `libEGL`/`libGL` headers are missing, report it to the admins instead of installing packages.

Run the pure-CPU unit tests first: `./test_measurement_window` and `python3 -m unittest discover scripts/tests`.

### 3.5 Reproduce the EXP-009 negative result on the EPFL A100 (baseline)

Purpose: confirm the OSC finding (time-slicing under standard APIs) on this host before any redirection work, and establish that the harness runs here. Start with a short smoke, then the full matrix.

```bash
python3 scripts/run-controlled-scheduling.py \
  --binary src/probe/vuda_native_probe \
  --output-dir evidence/epfl/exp009-smoke \
  --single-condition solo-render:threads --repetitions 1 --sizes 1024 \
  --duration-seconds 3 --warmup-seconds 1
```

The full OSC matrix used 6 conditions × 2 sizes × 5 repetitions, 5 s warmup, 15 s window (see [EXP-009 plan](../research/EXP009_CONTROLLED_SCHEDULING_PLAN.md)). Run it only on an otherwise idle GPU; `matrix.json` records `cuda_visible_devices`, `cuda_device_order`, and the identity manifest so a later reader can tell which GPU produced the data. Use the plan's acceptance criteria, not wall-clock throughput alone.

### 3.6 Profile with Nsight (optional at first)

Do not copy the A100 flags blindly. Discover the installed profiler and its supported metric sets on this host, then compare to the OSC capture:

```bash
command -v nsys && nsys --version
nsys profile --help | less
```

EXP-007 used `--gpuctxsw=true --gpu-metrics-devices=cuda-visible --gpu-metrics-set=ga100 --gpu-metrics-frequency=1000 --cpuctxsw=none` with Nsight `2025.6.3.541`. The `ga100` set matches an A100 only; an Ada card needs a different set that must be looked up in that GPU's documentation. Root on this host may make profiling counters accessible directly; still check `RmProfilingAdminOnly` in `/proc/driver/nvidia/params` and record the actual outcome. HES CUDA hardware tracing requires Blackwell or later, so expect the software fallback on A100/Ada.

## 4. Differences from OSC to remember

| Topic | OSC Ascend | EPFL (expected) |
| --- | --- | --- |
| Scheduler | Slurm; `SLURM_JOB_GPUS` binds the GPU | None assumed; mask with `CUDA_VISIBLE_DEVICES` |
| GPU count visible by default | 1 | 2; the identity guard refuses without a mask |
| Privilege | none | root available; approval still required for driver-level work |
| Modules | `module load cuda/12.8.1` | unknown; use system toolchain or ask admins |
| Profiler contention | `--gres=nsight` | unknown; check for DCGM/`nv-hostengine` in the collector |
| Evidence folder | `evidence/osc/` (git-ignored) | `evidence/epfl/` (git-ignored) |
| Shared host | multi-tenant | possibly shared; verify from collector |

## 5. Gate 5 staging on EPFL

Order of work after the baseline in §3:

1. Obtain the permission response (see [request draft](EPFL_PERMISSION_REQUEST.md)).
2. Check for the VUDA authors' release; as of 2026-12-08 nothing is published. A pre-release request is the fastest unblock.
3. Build the non-mutating observer from the [observer review](../research/GATE5_OBSERVER_REVIEW.md) contract and run it on **our own** processes only. Forward every original ioctl unchanged.
4. Reproduce the author's Vulkan/CUDA mechanism before native OpenGL redirection.
5. Treat SCG partitioning as a separate later gate.

The exact driver release on the EPFL host matters. The Gate 5 source map covers `580.95.05`. If EPFL runs a different release, the map must be redone for that release before any mutation.

## 6. Evidence handling

- Raw captures go under `evidence/epfl/`, git-ignored like `evidence/osc/`. Never commit hostnames, usernames, UUIDs, VPN details, or private paths.
- Record capture time in UTC separately from the conversation date.
- Public derivatives need review and sanitization as described in [PROVENANCE.md](../evidence/PROVENANCE.md).
- Record failed attempts and exact errors in the [research log](../research/RESEARCH_LOG.md).
