#!/usr/bin/env python3
"""Classify per-frame Capture Schema v1 JSONL records into PLAN-v3 §6.3 spike causes.

Usage:
  python3 tools/py/classify_spikes.py capture.jsonl [--window 60] [--json]
  python3 tools/py/classify_spikes.py --self-test
"""

from __future__ import annotations

import argparse
import json
import math
import statistics
import sys
import tempfile
import unittest
from pathlib import Path
from typing import Any

CAUSES = ("B1", "B2", "B3", "B4", "B5", "B6", "B8", "B9", "B10_B11")


def percentile(sorted_vals: list[float], pct: float) -> float:
    """Return linear-interpolated percentile from a pre-sorted non-empty list."""
    if not sorted_vals:
        return 0.0
    if len(sorted_vals) == 1:
        return sorted_vals[0]
    idx = (pct / 100.0) * (len(sorted_vals) - 1)
    lo = int(math.floor(idx))
    hi = int(math.ceil(idx))
    if lo == hi:
        return sorted_vals[lo]
    frac = idx - lo
    return sorted_vals[lo] * (1.0 - frac) + sorted_vals[hi] * frac


def classify_frame(rec: dict[str, Any], rolling_median_ms: float) -> str:
    """Classify one Capture Schema v1 record into NONE or B1..B10_B11 (PLAN-v3 §6.3)."""
    frame_ms = float(rec.get("frame_ms", 0.0))
    gate = max(1.5 * rolling_median_ms, 20.0)
    if frame_ms <= gate:
        return "NONE"

    if float(rec.get("create_shader_ms", 0.0)) > 2.0:
        return "B4"
    if float(rec.get("create_resource_ms", 0.0)) > 2.0 or float(rec.get("map_stall_ms", 0.0)) > 2.0:
        return "B5"
    if float(rec.get("file_wait_ms", 0.0)) > 2.0:
        return "B8"
    vram_budget = float(rec.get("vram_budget_mb", 0.0))
    if vram_budget > 0.0 and float(rec.get("vram_used_mb", 0.0)) > vram_budget:
        return "B6"

    gpu_ms = float(rec.get("gpu_ms", -1.0))
    if gpu_ms >= 0.0 and gpu_ms >= 0.9 * frame_ms:
        return "B1"

    present_block_ms = float(rec.get("present_block_ms", 0.0))
    if present_block_ms >= 8.0 and (gpu_ms < 0.0 or gpu_ms < 0.5 * frame_ms):
        return "B9"

    cpu_submit_ms = float(rec.get("cpu_submit_ms", 0.0))
    if cpu_submit_ms >= 8.0:
        return "B2"

    if gpu_ms >= 0.0 and gpu_ms < 0.5 * frame_ms:
        return "B3"

    return "B10_B11"


def analyze_records(records: list[dict[str, Any]], window: int = 60) -> dict[str, Any]:
    """Compute frame-time percentiles and spike-cause histogram for a capture."""
    win = max(1, window)
    histogram = {c: 0 for c in CAUSES}
    frame_times: list[float] = []
    overheads: list[float] = []
    spike_frames = 0
    over_16_7 = 0

    for i, rec in enumerate(records):
        fms = float(rec.get("frame_ms", 0.0))
        frame_times.append(fms)
        overheads.append(float(rec.get("mod_overhead_ms", 0.0)))
        if fms > 16.7:
            over_16_7 += 1

        start = max(0, i - win)
        hist_slice = frame_times[start:i]
        median = statistics.median(hist_slice) if hist_slice else fms
        cause = classify_frame(rec, median)
        if cause != "NONE":
            spike_frames += 1
            histogram[cause] += 1

    sorted_ft = sorted(frame_times)
    n = len(frame_times)
    return {
        "total_frames": n,
        "spike_frames": spike_frames,
        "frames_over_16_7ms": over_16_7,
        "pct_over_16_7ms": (100.0 * over_16_7 / n) if n else 0.0,
        "avg_ms": (sum(frame_times) / n) if n else 0.0,
        "p99_ms": percentile(sorted_ft, 99.0),
        "p999_ms": percentile(sorted_ft, 99.9),
        "worst_ms": sorted_ft[-1] if sorted_ft else 0.0,
        "stddev_ms": statistics.pstdev(frame_times) if n > 1 else 0.0,
        "avg_overhead_ms": (sum(overheads) / n) if n else 0.0,
        "histogram": histogram,
    }


def load_jsonl(paths: list[Path]) -> list[dict[str, Any]]:
    """Load all valid JSON object lines from one or more JSONL files."""
    out: list[dict[str, Any]] = []
    for path in paths:
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            s = line.strip()
            if not s:
                continue
            obj = json.loads(s)
            if isinstance(obj, dict) and "frame_ms" in obj:
                out.append(obj)
    return out


def format_human(summary: dict[str, Any], label: str) -> str:
    """Format capture summary + spike histogram as human-readable text."""
    lines = [
        f"=== Lab Spike Classification: {label} ===",
        f"Frames     : {summary['total_frames']} (spikes={summary['spike_frames']}, "
        f">16.7ms={summary['frames_over_16_7ms']} / {summary['pct_over_16_7ms']:.2f}%)",
        f"Timings    : avg={summary['avg_ms']:.3f}ms | p99={summary['p99_ms']:.3f}ms | "
        f"p99.9={summary['p999_ms']:.3f}ms | worst={summary['worst_ms']:.3f}ms | "
        f"stddev={summary['stddev_ms']:.3f}ms",
        f"Mod Overhd : {summary['avg_overhead_ms']:.4f} ms/frame",
        "Histogram  :",
    ]
    for cause in CAUSES:
        cnt = summary["histogram"][cause]
        if cnt > 0:
            lines.append(f"  {cause:<8} : {cnt}")
    if summary["spike_frames"] == 0:
        lines.append("  (no spikes > max(1.5x median, 20ms))")
    return "\n".join(lines)


class _SelfTest(unittest.TestCase):
    def test_classification_and_histogram(self) -> None:
        recs = [{"frame": i, "frame_ms": 16.4, "gpu_ms": 10.0} for i in range(1, 9)]
        recs.append({"frame": 9, "frame_ms": 34.0, "gpu_ms": 31.0})
        recs.append({"frame": 10, "frame_ms": 48.0, "create_shader_ms": 18.0, "gpu_ms": 10.0})
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp) / "cap.jsonl"
            p.write_text("\n".join(json.dumps(r) for r in recs) + "\n", encoding="utf-8")
            loaded = load_jsonl([p])
            res = analyze_records(loaded, window=5)
            self.assertEqual(res["total_frames"], 10)
            self.assertEqual(res["spike_frames"], 2)
            self.assertEqual(res["histogram"]["B1"], 1)
            self.assertEqual(res["histogram"]["B4"], 1)
            self.assertAlmostEqual(res["pct_over_16_7ms"], 20.0)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Classify SoulsFrame Lab JSONL spike causes.")
    parser.add_argument("jsonl_files", nargs="*", help="Capture Schema v1 JSONL file(s)")
    parser.add_argument("--window", type=int, default=60, help="Rolling median window (default 60)")
    parser.add_argument("--json", action="store_true", help="Emit JSON output")
    parser.add_argument("--self-test", action="store_true", help="Run built-in unit tests")
    args = parser.parse_args(argv)

    if args.self_test:
        suite = unittest.defaultTestLoader.loadTestsFromTestCase(_SelfTest)
        res = unittest.TextTestRunner(verbosity=2).run(suite)
        return 0 if res.wasSuccessful() else 1

    if not args.jsonl_files:
        parser.error("Provide at least one JSONL file or --self-test")

    paths = [Path(p) for p in args.jsonl_files]
    for p in paths:
        if not p.is_file():
            print(f"ERROR: File not found: {p}", file=sys.stderr)
            return 2

    records = load_jsonl(paths)
    summary = analyze_records(records, window=args.window)
    if args.json:
        print(json.dumps(summary, indent=2))
    else:
        print(format_human(summary, ", ".join(str(p) for p in paths)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
