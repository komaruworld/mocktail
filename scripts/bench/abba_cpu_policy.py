#!/usr/bin/env python3
"""ABBABA benchmark harness and statistical analyzer for Mocktail CPU policy."""

import argparse
import json
import math
import os
import platform
import random
import subprocess
import sys
import time
from pathlib import Path

try:
    import numpy as np
except ImportError:
    np = None


def sign_test_two_sided(diffs):
    """Exact two-sided binomial sign test on non-zero differences."""
    pos = sum(1 for d in diffs if d > 0)
    neg = sum(1 for d in diffs if d < 0)
    n = pos + neg
    if n == 0:
        return 1.0, pos, neg, 0
    k = min(pos, neg)
    p_one_tail = sum(math.comb(n, i) for i in range(0, k + 1)) * (0.5 ** n)
    p_val = min(1.0, 2.0 * p_one_tail)
    return p_val, pos, neg, n


def mann_whitney_u_z(a_vals, b_vals):
    """Normal-approximation Mann-Whitney U test (handles large pooled N)."""
    if np is not None:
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
            avg_rank = 0.5 * (i + 1 + j)
            ranks[order[i:j]] = avg_rank
            t = j - i
            if t > 1:
                tie_sum += t ** 3 - t
            i = j
        r1 = float(np.sum(ranks[:n1]))
        u1 = r1 - n1 * (n1 + 1) / 2.0
        mu = n1 * n2 / 2.0
        sigma = math.sqrt(
            (n1 * n2 / 12.0) * ((N + 1.0) - tie_sum / (N * (N - 1.0)))
        )
        if sigma == 0.0:
            return u1, 0.0, 1.0
        z = (u1 - mu) / sigma
        p = math.erfc(abs(z) / math.sqrt(2.0))
        return u1, z, p
    return 0.0, 0.0, 1.0


def bootstrap_ci_diff(a_vals, b_vals, stat_fn, resamples=10000, seed=42):
    """Bootstrap 95% CI for stat(B) - stat(A). Negative means B < A (faster)."""
    if np is not None:
        rng = np.random.default_rng(seed)
        a = np.asarray(a_vals, dtype=np.float64)
        b = np.asarray(b_vals, dtype=np.float64)
        # Subsample up to 20000 points per group if huge to keep 10k resamples fast.
        if len(a) > 20000:
            a = rng.choice(a, size=20000, replace=False)
        if len(b) > 20000:
            b = rng.choice(b, size=20000, replace=False)
        diffs = np.empty(resamples, dtype=np.float64)
        na, nb = len(a), len(b)
        batch = 500
        for start in range(0, resamples, batch):
            k = min(batch, resamples - start)
            idx_a = rng.integers(0, na, size=(k, na))
            idx_b = rng.integers(0, nb, size=(k, nb))
            sa = stat_fn(a[idx_a], axis=1)
            sb = stat_fn(b[idx_b], axis=1)
            diffs[start : start + k] = sb - sa
        lo, hi = np.percentile(diffs, [2.5, 97.5])
        obs = float(stat_fn(b, axis=0) - stat_fn(a, axis=0))
        return obs, float(lo), float(hi)
    rng = random.Random(seed)
    diffs = []
    for _ in range(resamples):
        sa = [rng.choice(a_vals) for _ in range(min(2000, len(a_vals)))]
        sb = [rng.choice(b_vals) for _ in range(min(2000, len(b_vals)))]
        diffs.append(stat_fn(sb) - stat_fn(sa))
    diffs.sort()
    return 0.0, diffs[int(0.025 * resamples)], diffs[int(0.975 * resamples)]


def host_metadata():
    gov = "unknown"
    gov_path = Path("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor")
    if gov_path.exists():
        gov = gov_path.read_text().strip()
    return {
        "uname": " ".join(platform.uname()),
        "governor": gov,
        "cpu_count": os.cpu_count(),
    }


def run_series(args, out_dir):
    out_dir.mkdir(parents=True, exist_ok=True)
    pattern = "ABBABA"
    runs = []
    total_runs = args.cycles * len(pattern)
    run_idx = 0

    for cycle in range(args.cycles):
        for label in pattern:
            run_idx += 1
            env = os.environ.copy()
            if label == "A":
                env_str = args.env_a
            else:
                env_str = args.env_b
            for kv in env_str.split():
                if "=" in kv:
                    k, v = kv.split("=", 1)
                    env[k] = v

            cmd = [
                args.bench_bin,
                "--mode",
                args.mode,
                "--duration-ms",
                str(args.duration_ms),
                "--bg-threads",
                str(args.bg_threads),
            ]
            t0 = time.time()
            proc = subprocess.run(
                cmd, env=env, capture_output=True, text=True, check=True
            )
            elapsed = time.time() - t0
            data = json.loads(proc.stdout)
            data["cycle"] = cycle
            data["label"] = label
            data["run_idx"] = run_idx
            data["wall_s"] = round(elapsed, 3)

            raw_file = out_dir / f"run_{run_idx:03d}_{label}.json"
            raw_file.write_text(json.dumps(data))
            runs.append(
                {k: v for k, v in data.items() if k != "samples_ns"}
            )
            print(
                f"[{args.name}] {run_idx}/{total_runs} ({label}) "
                f"mean={data['mean_ns']:.1f}ns p99={data['p99_ns']}ns "
                f"miss={data['miss_rate']*100:.3f}%",
                flush=True,
            )
            if run_idx < total_runs and args.pause_s > 0:
                time.sleep(args.pause_s)

    # Analyze paired adjacent A/B runs within each ABBABA cycle:
    # (0 vs 1: A1-B1), (2 vs 3: B2-A2), (4 vs 5: B3-A3) -> diff = B - A
    paired_p99_diffs = []
    paired_mean_diffs = []
    a_pooled = []
    b_pooled = []
    for cycle in range(args.cycles):
        base = cycle * 6
        c_runs = runs[base : base + 6]
        pairs = [(c_runs[0], c_runs[1]), (c_runs[3], c_runs[2]), (c_runs[5], c_runs[4])]
        for ra, rb in pairs:
            paired_p99_diffs.append(rb["p99_ns"] - ra["p99_ns"])
            paired_mean_diffs.append(rb["mean_ns"] - ra["mean_ns"])

    for r in runs:
        raw = json.loads((out_dir / f"run_{r['run_idx']:03d}_{r['label']}.json").read_text())
        if r["label"] == "A":
            a_pooled.extend(raw["samples_ns"])
        else:
            b_pooled.extend(raw["samples_ns"])

    p_sign_p99, pos_p99, neg_p99, n_p99 = sign_test_two_sided(paired_p99_diffs)
    p_sign_mean, pos_mean, neg_mean, n_mean = sign_test_two_sided(paired_mean_diffs)
    u_val, z_val, p_mwu = mann_whitney_u_z(a_pooled, b_pooled)

    if np is not None:
        obs_mean, ci_mean_lo, ci_mean_hi = bootstrap_ci_diff(
            a_pooled, b_pooled, np.mean, resamples=10000
        )
        obs_p99, ci_p99_lo, ci_p99_hi = bootstrap_ci_diff(
            a_pooled,
            b_pooled,
            lambda x, axis=0: np.percentile(x, 99, axis=axis),
            resamples=10000,
        )
    else:
        obs_mean, ci_mean_lo, ci_mean_hi = 0.0, 0.0, 0.0
        obs_p99, ci_p99_lo, ci_p99_hi = 0.0, 0.0, 0.0

    a_runs = [r for r in runs if r["label"] == "A"]
    b_runs = [r for r in runs if r["label"] == "B"]
    summary = {
        "name": args.name,
        "mode": args.mode,
        "cycles": args.cycles,
        "total_runs": total_runs,
        "duration_ms": args.duration_ms,
        "bg_threads": args.bg_threads,
        "env_a": args.env_a,
        "env_b": args.env_b,
        "host": host_metadata(),
        "a_aggregate": {
            "runs": len(a_runs),
            "samples": len(a_pooled),
            "mean_of_means_ns": sum(r["mean_ns"] for r in a_runs) / len(a_runs),
            "median_of_p99_ns": sorted(r["p99_ns"] for r in a_runs)[len(a_runs) // 2],
            "mean_miss_rate": sum(r["miss_rate"] for r in a_runs) / len(a_runs),
            "mean_nonvoluntary_ctxt": sum(r["nonvoluntary_ctxt_switches"] for r in a_runs) / len(a_runs),
        },
        "b_aggregate": {
            "runs": len(b_runs),
            "samples": len(b_pooled),
            "mean_of_means_ns": sum(r["mean_ns"] for r in b_runs) / len(b_runs),
            "median_of_p99_ns": sorted(r["p99_ns"] for r in b_runs)[len(b_runs) // 2],
            "mean_miss_rate": sum(r["miss_rate"] for r in b_runs) / len(b_runs),
            "mean_nonvoluntary_ctxt": sum(r["nonvoluntary_ctxt_switches"] for r in b_runs) / len(b_runs),
        },
        "stats": {
            "sign_test_p99": {"p": p_sign_p99, "b_gt_a": pos_p99, "b_lt_a": neg_p99, "n": n_p99},
            "sign_test_mean": {"p": p_sign_mean, "b_gt_a": pos_mean, "b_lt_a": neg_mean, "n": n_mean},
            "mann_whitney_u": {"u": u_val, "z": z_val, "p": p_mwu},
            "bootstrap_diff_mean_ns": {"obs": obs_mean, "ci95": [ci_mean_lo, ci_mean_hi]},
            "bootstrap_diff_p99_ns": {"obs": obs_p99, "ci95": [ci_p99_lo, ci_p99_hi]},
        },
    }
    summary_path = out_dir / "summary.json"
    summary_path.write_text(json.dumps(summary, indent=2))
    print(f"=== SUMMARY ({args.name}) ===")
    print(json.dumps(summary, indent=2))


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--name", required=True)
    p.add_argument("--bench-bin", required=True)
    p.add_argument("--mode", required=True, choices=["timer-idle", "timer-loaded", "frame"])
    p.add_argument("--duration-ms", type=int, default=400)
    p.add_argument("--bg-threads", type=int, default=12)
    p.add_argument("--cycles", type=int, default=10)
    p.add_argument("--pause-s", type=float, default=0.05)
    p.add_argument("--env-a", required=True)
    p.add_argument("--env-b", required=True)
    p.add_argument("--out-dir", required=True)
    args = p.parse_args()
    run_series(args, Path(args.out_dir))


if __name__ == "__main__":
    main()
