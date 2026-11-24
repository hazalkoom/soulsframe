# SoulsFrame Lab Capture How-To (P0 & A/B Verification)

Follow these copy-paste steps to capture repeatable P0 forensics and null-build overhead baselines before enabling any optimization module.

## 1. Pick 5+ Repeatable Scenes (Offline Only)

Use a fixed save and fixed camera or fixed 30–60s route for each scene:

1. **Baseline / Empty:** Firelink Shrine staring at a quiet wall/corner.
2. **GPU-Heavy 1 (Fog / Particles):** Cemetery of Ash or Smouldering Lake particle/fog vista.
3. **GPU-Heavy 2 (Vista):** Irithyll of the Boreal Valley bridge overlook.
4. **CPU-Heavy:** High Wall of Lothric / Lothric Castle enemy-dense courtyard.
5. **Streaming / Traversal:** Fast sprint or bonfire warp across an area boundary (triggers `B4`/`B5`/`B8` hitches).

Save captures under `bench/raw/<scene>_run<1..5>.jsonl`.

## 2. Configure `soulsframe.toml` (Capture / Null-Build Overhead)

Copy `dinput8.dll` and `soulsframe.toml` next to `DarkSoulsIII.exe`, switch Steam to **Offline Mode**, and edit `soulsframe.toml`:

```toml
[general]
offline_acknowledged = true
mod_enabled = true
log_level = "info"

[modules]
frame_telemetry = true
lab_capture = true
presentation = false
particles = false
upscaler = false
fps_unlock = false
textures = false
overlay = false

[lab]
output_file = "soulsframe_lab.jsonl"
capture_frames = 3600
gpu_timing = true
dump_frame = 0
```

- **Null-build overhead check:** Run 5 captures with all optimization modules `false` (above) vs 5 runs with `dinput8.dll` removed (measured via PresentMon/CapFrameX) to confirm mod overhead is `<= 0.15 ms/frame`.
- **Quality PNG dump:** Set `dump_frame = 300` (e.g. frame 300) to write `soulsframe_frame_300.png` next to `dinput8.dll`.

## 3. Emulating LOW-A / LOW-B / LOW-C on Fedora (Optional)

Approximate low-end hardware in Steam Launch Options (real Windows hardware still decides final gates):

- **2-core CPU (`LOW-C`):** `taskset -c 0,1 WINEDLLOVERRIDES="dinput8=n,b" %command%`
- **6 GB RAM cap:** `systemd-run --user --scope -p MemoryMax=6G <steam-cmd>`
- **GPU clock lock:** `nvidia-smi -lgc <min>,<max>` or AMD `pp_od_clk_voltage`

## 4. Analyze Captures Locally

```bash
# Spike-cause histogram per scene (P0 verdict input)
python3 tools/py/classify_spikes.py bench/raw/scene1_run1.jsonl

# A/B comparison (>= 5 runs baseline vs >= 5 runs variant)
python3 tools/py/ab_compare.py \
  --baseline bench/raw/base_run*.jsonl \
  --variant bench/raw/var_run*.jsonl \
  --game ds3 --profile LOW-A --module null_build \
  --out bench/$(date +%F)_ds3_null_build.md

# Visual quality gate (L1/L2)
python3 tools/py/quality_diff.py ref_300.png cand_300.png --heatmap diff_300.png
```
