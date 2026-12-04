#!/usr/bin/env python3
"""Live Roblox ABBABA benchmark runner using passive MOCKTAIL_TRACE_FPS=1 logs."""

import argparse
import json
import math
import os
import platform
import random
import re
import subprocess
import time
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None

PRESENT_RE = re.compile(
    r"\[fps\] vkQueuePresentKHR n=(\d+) avg=(\d+) us max=(\d+) us gap_max=(\d+) us"
)
MAIN_RE = re.compile(
    r"\[fps\] main n=(\d+) tick=(\d+) us sdl=(\d+) us .* pace_sleep=(\d+) us"
)
KICK_RE = re.compile(r"(Error Code:\s*26[78]|You were kicked)", re.IGNORECASE)


def sign_test_two_sided(diffs):
    pos = sum(1 for d in diffs if d > 0)
    neg = sum(1 for d in diffs if d < 0)
    n = pos + neg
    if n == 0:
        return 1.0, pos, neg, 0
    k = min(pos, neg)
    p_one = sum(math.comb(n, i) for i in range(0, k + 1)) * (0.5 ** n)
    return min(1.0, 2.0 * p_one), pos, neg, n


def mann_whitney_u_z(a_vals, b_vals):
    if np is None or not a_vals or not b_vals:
        return 0.0, 0.0, 1.0
    a = np.asarray(a_vals, dtype=np.float64)
    b = np.asarray(b_vals, dtype=np.float64)
    n1, n2 = len(a), len(b)
    combined = np.concatenate([a, b])
    order = np.argsort(combined, kind="mergesort")
    ranks = np.empty_like(order, dtype=np.float64)
    sorted_vals = combined[order]
    i = 0
    N = len(sorted_vals)
    tie_sum = 0.0
    while i < N:
        j = i + 1
        while j < N and sorted_vals[j] == sorted_vals[i]:
            j += 1
        ranks[order[i:j]] = 0.5 * (i + 1 + j)
        t = j - i
        if t > 1:
            tie_sum += t ** 3 - t
        i = j
    r1 = float(np.sum(ranks[:n1]))
    u1 = r1 - n1 * (n1 + 1) / 2.0
    mu = n1 * n2 / 2.0
    sigma = math.sqrt((n1 * n2 / 12.0) * ((N + 1.0) - tie_sum / (N * (N - 1.0))))
    if sigma == 0.0:
        return u1, 0.0, 1.0
    z = (u1 - mu) / sigma
    p = math.erfc(abs(z) / math.sqrt(2.0))
    return u1, z, p


def bootstrap_ci_diff(a_vals, b_vals, stat_fn, resamples=10000, seed=42):
    if np is None or not a_vals or not b_vals:
        return 0.0, 0.0, 0.0
    rng = np.random.default_rng(seed)
    a = np.asarray(a_vals, dtype=np.float64)
    b = np.asarray(b_vals, dtype=np.float64)
    na, nb = len(a), len(b)
    diffs = np.empty(resamples, dtype=np.float64)
    batch = 500
    for start in range(0, resamples, batch):
        k = min(batch, resamples - start)
        idx_a = rng.integers(0, na, size=(k, na))
        idx_b = rng.integers(0, nb, size=(k, nb))
        diffs[start : start + k] = stat_fn(b[idx_b], axis=1) - stat_fn(a[idx_a], axis=1)
    lo, hi = np.percentile(diffs, [2.5, 97.5])
    obs = float(stat_fn(b, axis=0) - stat_fn(a, axis=0))
    return obs, float(lo), float(hi)


def parse_log(text, warmup_s):
    present_samples = []
    main_samples = []
    kicks = []
    for line in text.splitlines():
        if KICK_RE.search(line):
            kicks.append(line.strip())
        m = PRESENT_RE.search(line)
        if m:
            present_samples.append(
                {
                    "fps": int(m.group(1)),
                    "avg_us": int(m.group(2)),
                    "max_us": int(m.group(3)),
                    "gap_max_us": int(m.group(4)),
                }
            )
        mm = MAIN_RE.search(line)
        if mm:
            main_samples.append(
                {
                    "n": int(mm.group(1)),
                    "tick_us": int(mm.group(2)),
                    "sdl_us": int(mm.group(3)),
                    "pace_sleep_us": int(mm.group(4)),
                }
            )
    steady_present = present_samples[warmup_s:]
    steady_main = main_samples[warmup_s:]
    return steady_present, steady_main, kicks


def run_live(args):
    out_dir = Path(args.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    pattern = "ABBABA"
    total_runs = args.cycles * len(pattern)
    runs = []
    run_idx = 0

    for cycle in range(args.cycles):
        for label in pattern:
            run_idx += 1
            env = os.environ.copy()
            env["MOCKTAIL_TRACE_FPS"] = "1"
            env["MOCKTAIL_AUTO_EXIT_AFTER_PRESENT_MS"] = str(args.present_ms)
            env_str = args.env_a if label == "A" else args.env_b
            for kv in env_str.split():
                if "=" in kv:
                    k, v = kv.split("=", 1)
                    env[k] = v

            cmd = [
                args.binary,
                "--windowed",
                "--launch-uri",
                f"roblox://placeId={args.place_id}",
            ]
            t0 = time.time()
            proc = subprocess.run(
                cmd,
                env=env,
                capture_output=True,
                text=True,
                timeout=max(90, args.present_ms // 1000 + 60),
            )
            wall_s = round(time.time() - t0, 2)
            combined = proc.stdout + "\n" + proc.stderr
            steady_present, steady_main, kicks = parse_log(combined, args.warmup_s)
            if kicks:
                print(f"ABORT: anti-cheat/disconnect symptom detected: {kicks}", flush=True)
                return 3

            avg_us_list = [s["avg_us"] for s in steady_present]
            gap_max_list = [s["gap_max_us"] for s in steady_present]
            max_us_list = [s["max_us"] for s in steady_present]
            fps_list = [s["fps"] for s in steady_present]

            run_record = {
                "run_idx": run_idx,
                "cycle": cycle,
                "label": label,
                "rc": proc.returncode,
                "wall_s": wall_s,
                "steady_samples": len(steady_present),
                "mean_fps": sum(fps_list) / len(fps_list) if fps_list else 0.0,
                "mean_avg_us": sum(avg_us_list) / len(avg_us_list) if avg_us_list else 0.0,
                "mean_max_us": sum(max_us_list) / len(max_us_list) if max_us_list else 0.0,
                "mean_gap_max_us": sum(gap_max_list) / len(gap_max_list) if gap_max_list else 0.0,
                "steady_present": steady_present,
                "steady_main": steady_main,
            }
            (out_dir / f"run_{run_idx:03d}_{label}.json").write_text(
                json.dumps(run_record)
            )
            runs.append(run_record)
            print(
                f"[{args.name}] {run_idx}/{total_runs} ({label}) rc={proc.returncode} "
                f"samples={len(steady_present)} fps={run_record['mean_fps']:.1f} "
                f"avg={run_record['mean_avg_us']:.1f}us gap_max={run_record['mean_gap_max_us']:.1f}us",
                flush=True,
            )
            if run_idx < total_runs and args.pause_s > 0:
                time.sleep(args.pause_s)

    paired_fps_diffs = []
    paired_avg_diffs = []
    paired_gap_diffs = []
    for cycle in range(args.cycles):
        base = cycle * 6
        c_runs = runs[base : base + 6]
        pairs = [(c_runs[0], c_runs[1]), (c_runs[3], c_runs[2]), (c_runs[5], c_runs[4])]
        for ra, rb in pairs:
            paired_fps_diffs.append(rb["mean_fps"] - ra["mean_fps"])
            paired_avg_diffs.append(rb["mean_avg_us"] - ra["mean_avg_us"])
            paired_gap_diffs.append(rb["mean_gap_max_us"] - ra["mean_gap_max_us"])

    a_avg = [s["avg_us"] for r in runs if r["label"] == "A" for s in r["steady_present"]]
    b_avg = [s["avg_us"] for r in runs if r["label"] == "B" for s in r["steady_present"]]
    a_gap = [s["gap_max_us"] for r in runs if r["label"] == "A" for s in r["steady_present"]]
    b_gap = [s["gap_max_us"] for r in runs if r["label"] == "B" for s in r["steady_present"]]
    a_fps = [s["fps"] for r in runs if r["label"] == "A" for s in r["steady_present"]]
    b_fps = [s["fps"] for r in runs if r["label"] == "B" for s in r["steady_present"]]

    p_sign_fps, pos_fps, neg_fps, n_fps = sign_test_two_sided(paired_fps_diffs)
    p_sign_avg, pos_avg, neg_avg, n_avg = sign_test_two_sided(paired_avg_diffs)
    p_sign_gap, pos_gap, neg_gap, n_gap = sign_test_two_sided(paired_gap_diffs)
    u_fps, z_fps, p_mwu_fps = mann_whitney_u_z(a_fps, b_fps)
    u_avg, z_avg, p_mwu_avg = mann_whitney_u_z(a_avg, b_avg)
    u_gap, z_gap, p_mwu_gap = mann_whitney_u_z(a_gap, b_gap)

    obs_fps, lo_fps, hi_fps = bootstrap_ci_diff(a_fps, b_fps, np.mean)
    obs_avg, lo_avg, hi_avg = bootstrap_ci_diff(a_avg, b_avg, np.mean)
    obs_gap, lo_gap, hi_gap = bootstrap_ci_diff(a_gap, b_gap, np.mean)
    obs_gap_p99, lo_gap_p99, hi_gap_p99 = bootstrap_ci_diff(
        a_gap, b_gap, lambda x, axis=0: np.percentile(x, 99, axis=axis)
    )

    summary = {
        "name": args.name,
        "place_id": args.place_id,
        "cycles": args.cycles,
        "total_runs": total_runs,
        "present_ms": args.present_ms,
        "warmup_s": args.warmup_s,
        "env_a": args.env_a,
        "env_b": args.env_b,
        "host": {"uname": " ".join(platform.uname()), "cpu_count": os.cpu_count()},
        "a_aggregate": {
            "samples": len(a_avg),
            "mean_fps": sum(a_fps) / len(a_fps) if a_fps else 0.0,
            "mean_avg_us": sum(a_avg) / len(a_avg) if a_avg else 0.0,
            "mean_gap_max_us": sum(a_gap) / len(a_gap) if a_gap else 0.0,
            "p99_gap_max_us": float(np.percentile(a_gap, 99)) if (np is not None and a_gap) else 0.0,
        },
        "b_aggregate": {
            "samples": len(b_avg),
            "mean_fps": sum(b_fps) / len(b_fps) if b_fps else 0.0,
            "mean_avg_us": sum(b_avg) / len(b_avg) if b_avg else 0.0,
            "mean_gap_max_us": sum(b_gap) / len(b_gap) if b_gap else 0.0,
            "p99_gap_max_us": float(np.percentile(b_gap, 99)) if (np is not None and b_gap) else 0.0,
        },
        "stats": {
            "sign_test_fps": {"p": p_sign_fps, "b_gt_a": pos_fps, "b_lt_a": neg_fps, "n": n_fps},
            "sign_test_avg_us": {"p": p_sign_avg, "b_gt_a": pos_avg, "b_lt_a": neg_avg, "n": n_avg},
            "sign_test_gap_max_us": {"p": p_sign_gap, "b_gt_a": pos_gap, "b_lt_a": neg_gap, "n": n_gap},
            "mann_whitney_fps": {"u": u_fps, "z": z_fps, "p": p_mwu_fps},
            "mann_whitney_avg_us": {"u": u_avg, "z": z_avg, "p": p_mwu_avg},
            "mann_whitney_gap_max_us": {"u": u_gap, "z": z_gap, "p": p_mwu_gap},
            "bootstrap_diff_fps": {"obs": obs_fps, "ci95": [lo_fps, hi_fps]},
            "bootstrap_diff_avg_us": {"obs": obs_avg, "ci95": [lo_avg, hi_avg]},
            "bootstrap_diff_gap_max_us": {"obs": obs_gap, "ci95": [lo_gap, hi_gap]},
            "bootstrap_diff_p99_gap_max_us": {"obs": obs_gap_p99, "ci95": [lo_gap_p99, hi_gap_p99]},
        },
    }
    (out_dir / "summary.json").write_text(json.dumps(summary, indent=2))
    print(f"=== LIVE SUMMARY ({args.name}) ===")
    print(json.dumps(summary, indent=2))
    return 0


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--name", required=True)
    p.add_argument("--binary", default="./build/mocktail")
    p.add_argument("--place-id", default="3260590327")
    p.add_argument("--present-ms", type=int, default=25000)
    p.add_argument("--warmup-s", type=int, default=10)
    p.add_argument("--cycles", type=int, default=10)
    p.add_argument("--pause-s", type=float, default=5.0)
    p.add_argument("--env-a", required=True)
    p.add_argument("--env-b", required=True)
    p.add_argument("--out-dir", required=True)
    args = p.parse_args()
    return run_live(args)


if __name__ == "__main__":
    raise SystemExit(main())
