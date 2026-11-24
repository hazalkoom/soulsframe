# Bench Report: `<game>` / `<module>` (`<YYYY-MM-DD>`)

- **Game / build SHA-256:** `<game>` / `<sha256>`
- **Profile:** `<LOW-A | LOW-B | LOW-C | real HW specs>`
- **Scenes:** `<5+ repeatable scenes>`
- **Runs per config:** baseline=`<>=5>`, variant=`<>=5>`
- **OS:** `<Windows 10/11 | Fedora Proton>`

## Frame-Time Summary

| Config | avg ms | p99 | p99.9 | % > 16.7 ms | worst | stddev |
|---|---:|---:|---:|---:|---:|---:|
| Baseline (no mod) | | | | | | |
| Null build (all modules off) | | | | | | |
| Variant (`<module>`) | | | | | | |

## Bootstrap 95% CI (Variant - Baseline)

- **p99 delta (ms):** `...`
- **% > 16.7ms delta:** `...`
- **Overhead (ms/frame, MB):** `...`

## Spike Cause Histogram

- **Baseline:** `...`
- **Variant:** `...`

## Quality Gate (L1 / L2 only)

- **SSIM:** `>= 0.99`
- **Perceptual MAE / FLIP:** `...`
- **% time at reduced quality (L2):** `0%`

**Verdict:** `effective | no effect | regression | inconclusive`

**Raw captures:** `bench/raw/...`
