#!/usr/bin/env python3
"""Compare baseline vs variant Capture Schema v1 JSONL runs with bootstrap 95% CIs.

Usage:
  python3 tools/py/ab_compare.py --baseline base_*.jsonl --variant var_*.jsonl \
      --game ds3 --module null_build --profile LOW-A --out bench/report.md
  python3 tools/py/ab_compare.py --self-test
"""

from __future__ import annotations

import argparse
import datetime as dt
import json
import random
import statistics
import sys
import tempfile
import unittest
from pathlib import Path
from typing import Any

SCRIPT_DIR = Path(__file__).resolve().parent
if str(SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPT_DIR))

from classify_spikes import CAUSES, analyze_records, load_jsonl, percentile  # noqa: E402


def bootstrap_diff_ci(
    baseline_vals: list[float],
    variant_vals: list[float],
    resamples: int = 1000,
    seed: int = 42,
) -> tuple[float, float, float]:
    """Return (median_diff, ci95_low, ci95_high) for (variant - baseline)."""
    if not baseline_vals or not variant_vals:
        return (0.0, 0.0, 0.0)
    rng = random.Random(seed)
    n_b = len(baseline_vals)
    n_v = len(variant_vals)
    point_diff = statistics.median(variant_vals) - statistics.median(baseline_vals)
    diffs: list[float] = []
    for _ in range(resamples):
        b_s = [baseline_vals[rng.randrange(n_b)] for _ in range(n_b)]
        v_s = [variant_vals[rng.randrange(n_v)] for _ in range(n_v)]
        diffs.append(statistics.median(v_s) - statistics.median(b_s))
    diffs.sort()
    return (point_diff, percentile(diffs, 2.5), percentile(diffs, 97.5))


def compare_runs(baseline_paths: list[Path], variant_paths: list[Path]) -> dict[str, Any]:
    """Compute per-run metrics, bootstrap CIs, histograms, and verdict."""
    base_runs = [analyze_records(load_jsonl([p])) for p in baseline_paths]
    var_runs = [analyze_records(load_jsonl([p])) for p in variant_paths]

    base_all = analyze_records(load_jsonl(baseline_paths))
    var_all = analyze_records(load_jsonl(variant_paths))

    p99_diff, p99_lo, p99_hi = bootstrap_diff_ci(
        [r["p99_ms"] for r in base_runs], [r["p99_ms"] for r in var_runs]
    )
    pct_diff, pct_lo, pct_hi = bootstrap_diff_ci(
        [r["pct_over_16_7ms"] for r in base_runs], [r["pct_over_16_7ms"] for r in var_runs]
    )

    if len(base_runs) < 5 or len(var_runs) < 5:
        verdict = "inconclusive"
    elif p99_hi < 0.0 or pct_hi < 0.0:
        verdict = "regression" if (p99_lo > 0.0 or pct_lo > 0.0) else "effective"
    elif p99_lo > 0.0 or pct_lo > 0.0:
        verdict = "regression"
    else:
        verdict = "no effect"

    return {
        "baseline_runs": len(base_runs),
        "variant_runs": len(var_runs),
        "baseline": base_all,
        "variant": var_all,
        "p99_diff_ms": p99_diff,
        "p99_ci95": [p99_lo, p99_hi],
        "pct_over_16_7ms_diff": pct_diff,
        "pct_over_16_7ms_ci95": [pct_lo, pct_hi],
        "overhead_delta_ms": var_all["avg_overhead_ms"] - base_all["avg_overhead_ms"],
        "verdict": verdict,
    }


def render_bench_markdown(
    cmp: dict[str, Any],
    game: str,
    sha256: str,
    profile: str,
    module: str,
    scenes: str,
    os_name: str,
) -> str:
    """Format a PLAN-v3 §6.6 bench report markdown document."""
    b = cmp["baseline"]
    v = cmp["variant"]
    today = dt.date.today().isoformat()

    hist_b = ", ".join(f"{c}:{b['histogram'][c]}" for c in CAUSES if b["histogram"][c] > 0) or "none"
    hist_v = ", ".join(f"{c}:{v['histogram'][c]}" for c in CAUSES if v["histogram"][c] > 0) or "none"

    return "\n".join(
        [
            f"# Bench Report: {game} / {module} ({today})",
            "",
            f"- **Game / build SHA-256:** {game} / `{sha256}`",
            f"- **Profile:** {profile}",
            f"- **Scenes:** {scenes}",
            f"- **Runs per config:** baseline={cmp['baseline_runs']}, variant={cmp['variant_runs']}",
            f"- **OS:** {os_name}",
            "",
            "## Frame-Time Summary",
            "",
            "| Config | avg ms | p99 | p99.9 | % > 16.7 ms | worst | stddev |",
            "|---|---:|---:|---:|---:|---:|---:|",
            f"| Baseline | {b['avg_ms']:.3f} | {b['p99_ms']:.3f} | {b['p999_ms']:.3f} | "
            f"{b['pct_over_16_7ms']:.2f}% | {b['worst_ms']:.3f} | {b['stddev_ms']:.3f} |",
            f"| Variant ({module}) | {v['avg_ms']:.3f} | {v['p99_ms']:.3f} | {v['p999_ms']:.3f} | "
            f"{v['pct_over_16_7ms']:.2f}% | {v['worst_ms']:.3f} | {v['stddev_ms']:.3f} |",
            "",
            "## Bootstrap 95% CI (Variant - Baseline)",
            "",
            f"- **p99 delta (ms):** {cmp['p99_diff_ms']:+.3f} "
            f"[{cmp['p99_ci95'][0]:+.3f}, {cmp['p99_ci95'][1]:+.3f}]",
            f"- **% > 16.7ms delta:** {cmp['pct_over_16_7ms_diff']:+.2f}% "
            f"[{cmp['pct_over_16_7ms_ci95'][0]:+.2f}%, {cmp['pct_over_16_7ms_ci95'][1]:+.2f}%]",
            f"- **Overhead (ms/frame):** baseline={b['avg_overhead_ms']:.4f}, "
            f"variant={v['avg_overhead_ms']:.4f} (delta={cmp['overhead_delta_ms']:+.4f})",
            "",
            "## Spike Cause Histogram",
            "",
            f"- **Baseline:** {hist_b}",
            f"- **Variant:** {hist_v}",
            "",
            f"**Verdict:** `{cmp['verdict']}`",
            "",
        ]
    )


class _SelfTest(unittest.TestCase):
    def test_five_run_effective_improvement(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            base_files: list[Path] = []
            var_files: list[Path] = []
            for run in range(5):
                bp = tdir / f"base_{run}.jsonl"
                vp = tdir / f"var_{run}.jsonl"
                b_recs = [{"frame": i, "frame_ms": 22.0 + (i % 3), "gpu_ms": 20.0} for i in range(40)]
                v_recs = [{"frame": i, "frame_ms": 15.8 + (i % 2) * 0.2, "gpu_ms": 14.0} for i in range(40)]
                bp.write_text("\n".join(json.dumps(r) for r in b_recs) + "\n", encoding="utf-8")
                vp.write_text("\n".join(json.dumps(r) for r in v_recs) + "\n", encoding="utf-8")
                base_files.append(bp)
                var_files.append(vp)

            cmp = compare_runs(base_files, var_files)
            self.assertEqual(cmp["verdict"], "effective")
            self.assertLess(cmp["p99_ci95"][1], 0.0)
            md = render_bench_markdown(cmp, "ds3", "deadbeef", "LOW-A", "test_mod", "scene1", "Windows 11")
            self.assertIn("**Verdict:** `effective`", md)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="A/B compare SoulsFrame Lab JSONL runs.")
    parser.add_argument("--baseline", nargs="*", default=[], help="Baseline JSONL runs")
    parser.add_argument("--variant", nargs="*", default=[], help="Variant JSONL runs")
    parser.add_argument("--game", default="ds3")
    parser.add_argument("--sha256", default="unrecorded")
    parser.add_argument("--profile", default="LOW-A")
    parser.add_argument("--module", default="null_build")
    parser.add_argument("--scenes", default="5_scenes")
    parser.add_argument("--os", dest="os_name", default="Windows 11")
    parser.add_argument("--out", help="Write markdown report path")
    parser.add_argument("--json", action="store_true", help="Print JSON instead of markdown")
    parser.add_argument("--self-test", action="store_true", help="Run built-in unit tests")
    args = parser.parse_args(argv)

    if args.self_test:
        suite = unittest.defaultTestLoader.loadTestsFromTestCase(_SelfTest)
        res = unittest.TextTestRunner(verbosity=2).run(suite)
        return 0 if res.wasSuccessful() else 1

    if not args.baseline or not args.variant:
        parser.error("--baseline and --variant are required unless --self-test is passed")

    base_paths = [Path(p) for p in args.baseline]
    var_paths = [Path(p) for p in args.variant]
    for p in base_paths + var_paths:
        if not p.is_file():
            print(f"ERROR: File not found: {p}", file=sys.stderr)
            return 2

    cmp = compare_runs(base_paths, var_paths)
    if args.json:
        print(json.dumps(cmp, indent=2))
        return 0

    md = render_bench_markdown(
        cmp, args.game, args.sha256, args.profile, args.module, args.scenes, args.os_name
    )
    if args.out:
        out_path = Path(args.out)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(md, encoding="utf-8")
        print(f"Wrote bench report: {out_path}")
    else:
        print(md)
    return 0


if __name__ == "__main__":
    sys.exit(main())
