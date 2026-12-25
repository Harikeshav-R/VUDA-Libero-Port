#!/usr/bin/env python
"""LIBERO render-wait profile.

Question answered: when a real LIBERO env (MuJoCo, EGL OpenGL offscreen render) shares one NVIDIA GPU with a
CUDA policy, how much wall time does rendering lose to GPU time-slicing?  That is the upper bound on what any
spatial-sharing scheme (VUDA, CiG, ...) could win back.  Nothing here changes how work is scheduled.

Roles (all share one wall-clock epoch so windows line up across processes):
  env     K x LIBERO env stepping with random actions; times every MjSim.render call and MjSim.step.
  policy  stand-in CUDA policy (torchvision model, synchronised per inference, optional duty cycle).
  seq     ONE process, LIBERO-style closed loop: env.step() then policy inference, no overlap.
  all     orchestrator: runs env-solo, policy-solo, env+policy concurrently, and seq; prints a summary.

The policy is a STAND-IN for compute load, not LIBERO's trained policy.
"""
import argparse, ctypes, json, os, subprocess, sys, tempfile, time

# ----------------------------------------------------------------------------- helpers
def now_ns():
    return time.time_ns()

def wait_until(ep_ns):
    while now_ns() < ep_ns:
        time.sleep(0.0002)

def check_epoch(args, what):
    late = (now_ns() - args.epoch) / 1e9
    if late > 0:
        raise SystemExit(f"{what} missed the shared epoch by {late:.1f}s; raise --startup")

def pct(a, p):
    if not a:
        return float("nan")
    a = sorted(a)
    return a[min(len(a) - 1, int(len(a) * p / 100))]

def gpu_bus():
    cmd = ["nvidia-smi", "--query-gpu=pci.bus_id", "--format=csv,noheader"]
    first = os.environ.get("CUDA_VISIBLE_DEVICES", "").split(",")[0]
    if first.isdigit():
        cmd = cmd[:1] + ["-i", first] + cmd[1:]
    return subprocess.check_output(cmd, text=True).split("\n")[0].strip()

def summarize(us):
    if not us:
        return {"n": 0}
    return {"n": len(us), "mean": sum(us) / len(us), "p50": pct(us, 50), "p95": pct(us, 95), "p99": pct(us, 99), "max": max(us)}

def egl_index_for_gpu():
    """Index of the EGL device that is the GPU Slurm gave us (PCI match). Never trust index 0: EGL also lists
    GPUs that belong to other jobs on the node."""
    cmd = ["nvidia-smi", "--query-gpu=pci.bus_id", "--format=csv,noheader"]
    first = os.environ.get("CUDA_VISIBLE_DEVICES", "").split(",")[0]
    if first.isdigit():
        cmd = cmd[:1] + ["-i", first] + cmd[1:]
    bus = subprocess.check_output(cmd, text=True).split("\n")[0].strip()
    want = bus.lower().split(":", 1)[1]  # drop the 00000000: domain prefix -> 81:00.0
    egl = ctypes.CDLL("libEGL.so.1")
    egl.eglGetProcAddress.restype = ctypes.c_void_p
    q = egl.eglGetProcAddress(b"eglQueryDevicesEXT")
    qs = egl.eglGetProcAddress(b"eglQueryDeviceStringEXT")
    qd = ctypes.CFUNCTYPE(ctypes.c_uint, ctypes.c_int, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(ctypes.c_int))(q)
    qstr = ctypes.CFUNCTYPE(ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int)(qs)
    devs = (ctypes.c_void_p * 32)()
    n = ctypes.c_int()
    qd(32, devs, ctypes.byref(n))
    for i in range(n.value):
        f = qstr(devs[i], 0x3233)  # EGL_DRM_DEVICE_FILE_EXT
        if not f:
            continue
        link = os.path.join("/sys/class/drm", os.path.basename(f.decode()), "device")
        try:
            if want in os.path.realpath(link):
                return i
        except OSError:
            pass
    raise RuntimeError(f"no EGL device matches GPU {bus}")

# ----------------------------------------------------------------------------- env
class Rec:
    """Per-env-step timing accumulators; only records inside the measurement window."""
    def __init__(self, t0, t1):
        self.t0, self.t1 = t0, t1
        self.render_us, self.step_us, self.sim_us, self.renders_per_step = [], [], [], []
        self._r = self._s = self._n = 0

    def active(self):
        t = now_ns()
        return self.t0 <= t < self.t1

def make_env(args, idx):
    os.environ["MUJOCO_GL"] = "egl"
    os.environ["PYOPENGL_PLATFORM"] = "egl"
    os.environ["MUJOCO_EGL_DEVICE_ID"] = str(idx)
    from libero.libero import benchmark, get_libero_path
    from libero.libero.envs import OffScreenRenderEnv
    suite = benchmark.get_benchmark_dict()[args.suite]()
    task = suite.get_task(args.task)
    bddl = os.path.join(get_libero_path("bddl_files"), task.problem_folder, task.bddl_file)
    env = OffScreenRenderEnv(bddl_file_name=bddl, camera_heights=args.res, camera_widths=args.res, render_gpu_device_id=idx)
    env.seed(args.seed)
    env.reset()
    return env, task

def instrument(rec):
    """Wrap MjSim.render and MjSim.step. render() ends in a pixel read-back, so its wall time includes any wait
    for the GPU to schedule our context."""
    import robosuite.utils.binding_utils as bu
    cls = bu.MjSim
    o_render, o_step = cls.render, cls.step

    def render(self, *a, **k):
        if not rec.active():
            return o_render(self, *a, **k)
        t = now_ns()
        out = o_render(self, *a, **k)
        d = now_ns() - t
        rec._r += d
        rec._n += 1
        rec.render_us.append(d / 1e3)
        return out

    def step(self, *a, **k):
        if not rec.active():
            return o_step(self, *a, **k)
        t = now_ns()
        out = o_step(self, *a, **k)
        rec._s += now_ns() - t
        return out

    cls.render, cls.step = render, step

def env_loop(env, rec, end_ns, np, act_dim, policy=None):
    steps = 0
    while now_ns() < end_ns:
        a = np.random.uniform(-0.3, 0.3, act_dim)
        rec._r = rec._s = rec._n = 0
        t = now_ns()
        _, _, done, _ = env.step(a)
        d = now_ns() - t
        if policy is not None:
            policy()
        if rec.t0 <= t < rec.t1:
            rec.step_us.append(d / 1e3)
            rec.sim_us.append(rec._s / 1e3)
            rec.renders_per_step.append(rec._n)
            steps += 1
        if done or env.env.done:
            env.reset()
    return steps

def role_env(args):
    import numpy as np
    idx = egl_index_for_gpu()
    env, task = make_env(args, idx)
    rec = Rec(args.epoch, args.epoch + int(args.secs * 1e9))
    instrument(rec)
    act_dim = env.env.action_spec[0].shape[0]
    check_epoch(args, "env")
    env_loop(env, rec, args.epoch, np, act_dim)  # warm-up until epoch (not recorded)
    steps = env_loop(env, rec, rec.t1, np, act_dim)
    out = {"role": "env", "egl_index": idx, "gpu_bus": gpu_bus(), "task": task.name, "res": args.res, "steps": steps, "steps_per_s": steps / args.secs,
           "step_us": summarize(rec.step_us), "render_call_us": summarize(rec.render_us), "sim_step_per_envstep_us": summarize(rec.sim_us),
           "renders_per_step_mean": sum(rec.renders_per_step) / max(1, len(rec.renders_per_step))}
    json.dump(out, open(args.out, "w"))

# ----------------------------------------------------------------------------- policy
def build_policy(args):
    import torch, torchvision
    torch.backends.cudnn.benchmark = True
    m = getattr(torchvision.models, args.model)(weights=None).cuda().eval()
    size = 224 if args.model.startswith("vit") else args.res
    x = torch.randn(args.batch, 3, size, size, device="cuda")

    def infer():
        with torch.inference_mode():
            m(x)
        torch.cuda.synchronize()
    return infer

def role_warm(args):
    """Keeps GPU clocks up with ~1-3% duty of tiny kernels, so the env baseline is not measured at idle clocks."""
    import torch
    a = torch.randn(512, 512, device="cuda")
    for _ in range(20):
        a @ a
    torch.cuda.synchronize()
    check_epoch(args, "warm")
    wait_until(args.epoch)
    end = args.epoch + int(args.secs * 1e9)
    n = 0
    while now_ns() < end:
        for _ in range(8):
            a @ a
        torch.cuda.synchronize()
        n += 1
        time.sleep(0.003)
    json.dump({"role": "warm", "iters": n}, open(args.out, "w"))

def role_spin(args):
    check_epoch(args, "spin")
    wait_until(args.epoch)
    end = args.epoch + int(args.secs * 1e9)
    x = 0
    while now_ns() < end:
        for _ in range(20000):
            x += 1
    json.dump({"role": "spin"}, open(args.out, "w"))

def role_policy(args):
    infer = build_policy(args)
    for _ in range(10):
        infer()
    check_epoch(args, "policy")
    wait_until(args.epoch)
    end = args.epoch + int(args.secs * 1e9)
    lat = []
    while now_ns() < end:
        t = now_ns()
        infer()
        d = (now_ns() - t) / 1e3
        lat.append(d)
        if args.duty < 1.0:
            time.sleep(d / 1e6 * (1 - args.duty) / args.duty)
    json.dump({"role": "policy", "model": args.model, "batch": args.batch, "duty": args.duty, "infer_us": summarize(lat), "infer_per_s": len(lat) / args.secs}, open(args.out, "w"))

# ----------------------------------------------------------------------------- seq (closed loop, no overlap)
def role_seq(args):
    import numpy as np
    idx = egl_index_for_gpu()
    env, task = make_env(args, idx)
    infer = build_policy(args)
    for _ in range(10):
        infer()
    rec = Rec(args.epoch, args.epoch + int(args.secs * 1e9))
    instrument(rec)
    act_dim = env.env.action_spec[0].shape[0]
    cyc = []
    check_epoch(args, "seq")
    env_loop(env, rec, args.epoch, np, act_dim)
    end = rec.t1
    infer_us = []
    while now_ns() < end:
        a = np.random.uniform(-0.3, 0.3, act_dim)
        t0 = now_ns()
        _, _, done, _ = env.step(a)
        t1 = now_ns()
        infer()
        t2 = now_ns()
        if rec.t0 <= t0:
            cyc.append((t2 - t0) / 1e3)
            infer_us.append((t2 - t1) / 1e3)
            rec.step_us.append((t1 - t0) / 1e3)
        if done or env.env.done:
            env.reset()
    json.dump({"role": "seq", "model": args.model, "batch": args.batch, "cycle_us": summarize(cyc), "env_step_us": summarize(rec.step_us), "infer_us": summarize(infer_us),
               "cycles_per_s": len(cyc) / args.secs}, open(args.out, "w"))

# ----------------------------------------------------------------------------- orchestrator
def spawn(role, args, ep, out, extra=()):
    cmd = [sys.executable, os.path.abspath(__file__), role, "--epoch", str(ep), "--secs", str(args.secs), "--out", out,
           "--suite", args.suite, "--task", str(args.task), "--res", str(args.res), "--model", args.model, "--batch", str(args.batch),
           "--duty", str(args.duty), "--seed", str(args.seed), *extra]
    return subprocess.Popen(cmd)

CLK = {}

def sample_clocks(ep, secs):
    """Background nvidia-smi sampler; keeps SM clock / power for samples inside [ep, ep+secs]."""
    cmd = ["nvidia-smi", "--query-gpu=timestamp,clocks.sm,power.draw", "--format=csv,noheader,nounits", "-lms", "250"]
    first = os.environ.get("CUDA_VISIBLE_DEVICES", "").split(",")[0]
    if first.isdigit():
        cmd += ["-i", first]
    return subprocess.Popen(cmd, stdout=subprocess.PIPE, text=True)

def clock_stats(proc, ep, secs):
    proc.terminate()
    out = proc.stdout.read()
    clk, pw = [], []
    for line in out.splitlines():
        try:
            ts, c, p = [x.strip() for x in line.split(",")]
            t = time.mktime(time.strptime(ts.split(".")[0], "%Y/%m/%d %H:%M:%S")) + float("0." + ts.split(".")[1])
            if ep / 1e9 <= t <= ep / 1e9 + secs:
                clk.append(float(c))
                pw.append(float(p))
        except ValueError:
            pass
    return {"sm_mhz_mean": sum(clk) / len(clk), "sm_mhz_min": min(clk), "power_w_mean": sum(pw) / len(pw), "n": len(clk)} if clk else {"n": 0}

def run_cond(name, roles, args, tmp):
    """roles: list of (role, extra_args). Returns list of result dicts."""
    ep = now_ns() + int(args.startup * 1e9)
    smi = sample_clocks(ep, args.secs)
    procs = []
    for i, (r, extra) in enumerate(roles):
        out = os.path.join(tmp, f"{name}_{r}{i}.json")
        procs.append((out, spawn(r, args, ep, out, extra + ["--seed", str(args.seed + i)] if r == "env" else extra)))
    res = []
    for out, p in procs:
        rc = p.wait()
        if rc != 0:
            smi.terminate()
            raise SystemExit(f"{name}: {out} exited rc={rc}")
        res.append(json.load(open(out)))
    CLK[name] = clock_stats(smi, ep, args.secs)
    return res

def role_all(args):
    import copy
    tmp = tempfile.mkdtemp(prefix="lrw_")
    K = args.envs
    envs = [("env", [])] * K
    print(f"# envs={K} res={args.res} models={args.models} duty={args.duty} secs={args.secs} gpu={gpu_bus()}", flush=True)
    solo_env = run_cond("env_solo", envs, args, tmp)
    seq_solo_env = run_cond("env_solo_1", [("env", [])], args, tmp)
    cpu_ctl = run_cond("env_cpuctl", envs + [("spin", [])], args, tmp)  # same CPU pressure as a policy process, zero GPU work
    warm = run_cond("env_warm", envs + [("warm", [])], args, tmp)  # clocks held up by a near-idle GPU process
    allsum = []
    for spec in args.models.split(","):
        m, b = spec.split(":")
        a = copy.copy(args)
        a.model, a.batch = m, int(b)
        allsum.append(one_model(a, K, envs, solo_env, seq_solo_env, cpu_ctl, warm, tmp))
    json.dump(allsum, open(args.out, "w"), indent=1)

def one_model(args, K, envs, solo_env, seq_solo_env, cpu_ctl, warm, tmp):
    tag = f"{args.model}_b{args.batch}"
    solo_pol = run_cond(f"pol_solo_{tag}", [("policy", [])], args, tmp)
    both = run_cond(f"both_{tag}", envs + [("policy", [])], args, tmp)
    seq = run_cond(f"seq_{tag}", [("seq", [])], args, tmp)

    def avg_env(rs, key, f):
        vals = [r[key][f] for r in rs if r["role"] == "env"]
        return sum(vals) / len(vals)

    def tot(rs):
        return sum(r["steps_per_s"] for r in rs if r["role"] == "env")

    rs0, rs1 = avg_env(solo_env, "render_call_us", "mean"), avg_env(both, "render_call_us", "mean")
    rp99_0, rp99_1 = avg_env(solo_env, "render_call_us", "p99"), avg_env(both, "render_call_us", "p99")
    st0, st1 = avg_env(solo_env, "step_us", "mean"), avg_env(both, "step_us", "mean")
    rps = sum(r["renders_per_step_mean"] for r in both if r["role"] == "env") / K
    pol0 = solo_pol[0]["infer_us"]["mean"]
    pol1 = [r for r in both if r["role"] == "policy"][0]["infer_us"]["mean"]
    render_wait_frac = (rs1 - rs0) * rps / st1
    s = seq[0]
    summary = {
        "config": {"envs": K, "res": args.res, "model": args.model, "batch": args.batch, "duty": args.duty},
        "env_solo": {"steps_per_s_total": tot(solo_env), "step_us_mean": st0, "render_call_us_mean": rs0, "render_call_us_p99": rp99_0,
                     "renders_per_step": rps, "sim_step_us_mean": avg_env(solo_env, "sim_step_per_envstep_us", "mean")},
        "policy_solo": {"infer_us_mean": pol0, "infer_per_s": solo_pol[0]["infer_per_s"]},
        "env_with_policy": {"steps_per_s_total": tot(both), "step_us_mean": st1, "render_call_us_mean": rs1, "render_call_us_p99": rp99_1},
        "env_with_cpu_spinner": {"steps_per_s_total": tot(cpu_ctl), "step_us_mean": avg_env(cpu_ctl, "step_us", "mean"),
                                 "render_call_us_mean": avg_env(cpu_ctl, "render_call_us", "mean"), "render_call_us_p99": avg_env(cpu_ctl, "render_call_us", "p99")},
        "env_with_warm_gpu": {"steps_per_s_total": tot(warm), "step_us_mean": avg_env(warm, "step_us", "mean"),
                              "render_call_us_mean": avg_env(warm, "render_call_us", "mean"), "render_call_us_p99": avg_env(warm, "render_call_us", "p99")},
        "clocks": {"env_warm": CLK["env_warm"], "env_solo": CLK["env_solo"], "env_cpuctl": CLK["env_cpuctl"], "pol_solo": CLK[f"pol_solo_{tag}"], "both": CLK[f"both_{tag}"]},
        "policy_with_envs": {"infer_us_mean": pol1, "infer_per_s": [r for r in both if r["role"] == "policy"][0]["infer_per_s"]},
        "derived": {"render_call_inflation_x": rs1 / rs0, "render_call_p99_inflation_x": rp99_1 / rp99_0, "env_step_inflation_x": st1 / st0,
                    "render_wait_fraction_of_env_step": render_wait_frac, "env_throughput_retained": tot(both) / tot(solo_env),
                    "policy_slowdown_x": pol1 / pol0},
        "sequential_loop_1env": {"cycle_us_mean": s["cycle_us"]["mean"], "env_step_us_mean": s["env_step_us"]["mean"], "infer_us_mean": s["infer_us"]["mean"],
                                 "env_solo_step_us_mean": seq_solo_env[0]["step_us"]["mean"], "cycles_per_s": s["cycles_per_s"]},
    }
    summary["raw"] = {"env_solo": solo_env, "env_cpuctl": cpu_ctl, "env_warm": warm, "policy_solo": solo_pol, "both": both, "seq": seq}
    print(json.dumps({k: v for k, v in summary.items() if k != "raw"}, indent=1), flush=True)
    return summary

def main():
    p = argparse.ArgumentParser()
    p.add_argument("role", choices=["env", "policy", "seq", "spin", "warm", "all"])
    p.add_argument("--epoch", type=int, default=0)
    p.add_argument("--secs", type=float, default=15)
    p.add_argument("--out", default="lrw.json")
    p.add_argument("--suite", default="libero_spatial")
    p.add_argument("--task", type=int, default=0)
    p.add_argument("--res", type=int, default=128)
    p.add_argument("--model", default="resnet18")
    p.add_argument("--batch", type=int, default=4)
    p.add_argument("--duty", type=float, default=1.0)
    p.add_argument("--envs", type=int, default=4)
    p.add_argument("--models", default="resnet18:4,resnet50:16,vit_b_16:16", help="model:batch,... swept by 'all'")
    p.add_argument("--seed", type=int, default=0)
    p.add_argument("--startup", type=float, default=45, help="seconds until the shared measurement epoch")
    a = p.parse_args()
    {"env": role_env, "policy": role_policy, "seq": role_seq, "spin": role_spin, "warm": role_warm, "all": role_all}[a.role](a)

if __name__ == "__main__":
    main()
