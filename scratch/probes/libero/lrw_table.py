import json, sys

def mhz(k, key):
    return k.get(key, {}).get("sm_mhz_mean", float("nan"))

for path in sys.argv[1:]:
    d = json.load(open(path))
    e = d[0]["env_solo"]
    cfg0 = d[0]["config"]
    print("###", path, f"| {cfg0['envs']} envs, res {cfg0['res']}")
    ck = d[0]["clocks"]
    print(f"env solo      : sim_step {e['sim_step_us_mean']/1e3:.2f} ms | render {e['render_call_us_mean']:.0f} us x {e['renders_per_step']:.1f}/step | step {e['step_us_mean']/1e3:.1f} ms | {e['steps_per_s_total']:.0f} steps/s | SM {mhz(ck,'env_solo'):.0f} MHz")
    c = d[0]["env_with_cpu_spinner"]
    print(f"env + CPU spin: render {c['render_call_us_mean']:.0f} us (p99 {c['render_call_us_p99']:.0f}) | step {c['step_us_mean']/1e3:.1f} ms | SM {mhz(ck,'env_cpuctl'):.0f} MHz")
    w = d[0].get("env_with_warm_gpu")
    if w:
        print(f"env + warm GPU: render {w['render_call_us_mean']:.0f} us (p99 {w['render_call_us_p99']:.0f}) | step {w['step_us_mean']/1e3:.1f} ms | SM {mhz(ck,'env_warm'):.0f} MHz   <- clock-matched baseline")
    base_name = "warm" if w else "cpuctl"
    print(f"baseline for 'GPU-attributable' = env + {base_name}")
    print(f"{'policy':14} {'render us base->+policy':>25} {'p99 us base->+pol':>20} {'step ms base->+pol':>20} {'render wait/step':>17} {'step infl':>9} {'pol slow':>9} {'SM pol_solo/both':>17} | {'seq env+infer=cycle ms':>24}")
    for s in d:
        cfg, e0, e1, dv, sq, k = s["config"], s["env_solo"], s["env_with_policy"], s["derived"], s["sequential_loop_1env"], s["clocks"]
        b = s.get("env_with_warm_gpu") or s["env_with_cpu_spinner"]
        wait = (e1["render_call_us_mean"] - b["render_call_us_mean"]) * e0["renders_per_step"] / e1["step_us_mean"]
        print(f"{cfg['model']+' b'+str(cfg['batch']):14} {b['render_call_us_mean']:11.0f} -> {e1['render_call_us_mean']:<9.0f} {b['render_call_us_p99']:9.0f} -> {e1['render_call_us_p99']:<8.0f} "
              f"{b['step_us_mean']/1e3:9.1f} -> {e1['step_us_mean']/1e3:<7.1f} {100*wait:15.1f}% {e1['step_us_mean']/b['step_us_mean']:8.2f}x {dv['policy_slowdown_x']:8.2f}x "
              f"{mhz(k,'pol_solo'):8.0f}/{mhz(k,'both'):<8.0f} | {sq['env_step_us_mean']/1e3:6.1f}+{sq['infer_us_mean']/1e3:5.1f}={sq['cycle_us_mean']/1e3:6.1f}")
