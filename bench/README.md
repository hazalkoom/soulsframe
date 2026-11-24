# SoulsFrame Bench Reports

This directory stores real-hardware A/B benchmark reports (`<date>_<game>_<module>_<commit>.md`) generated from Capture Schema v1 JSONL runs.

- See [`TEMPLATE.md`](TEMPLATE.md) for the required report format (`PLAN-v3-low-end-lossless.md` §6.6).
- See [`../docs/CAPTURE-HOWTO.md`](../docs/CAPTURE-HOWTO.md) for exact capture, low-end emulation, and A/B comparison steps.
- Never commit raw game binaries or multi-megabyte trace files (`bench/raw/` is for local analysis only unless small summaries are kept).
