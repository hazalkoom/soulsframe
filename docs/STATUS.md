# SoulsFrame Module & Feature Status

Status vocabulary: `effective` | `no effect` | `regression` | `scaffolding` | `unverified` | `inconclusive`

| Module | Status | Evidence / Reason |
|---|---|---|
| `FrameTelemetry` | `unverified` | `src/core/dllmain.cpp:31-43`, `src/gfx/d3d11/swapchain_hook.cpp`; Wine smoke-tested, real DS3 bench report pending. |
| `Presentation` | `unverified` | `src/gfx/d3d11/presentation_module.cpp`, `src/timing/frame_pacer.cpp:78-84`; Wine smoke-tested, spin-wait overhead unmeasured on 2–4 core CPUs, no DS3 bench report. |
| `Probe` | `unverified` | `src/probe/probe_module.cpp`, `src/gfx/d3d11/context_hook.cpp`, `src/gfx/d3d11/gpu_timer.cpp`; Wine smoke-tested, real DS3 capture pending. |
| `Particles` | `scaffolding` | `src/gfx/d3d11/particle_module.cpp:314-339`, `src/games/ds3/render.cpp:7-25`; `half_res`/`viewport_scaled` is a no-op, `finish_d3d11_draw` empty, heuristics unvalidated on real DS3. |
| `Upscaler` | `regression` | `src/gfx/d3d11/upscaler_module.cpp:39-81`; copies full-res backbuffer and runs RCAS sharpen only (`easu_con0..3` unread); adds GPU pass with no render-scale reduction; v1.0.0 owner test showed no FPS gain. |
| `FpsUnlock` | `scaffolding` | `src/timing/fps_unlock_module.cpp:37-42`, `re/db/builds.json`, `re/db/ds3_sigs.toml`; empty signature DB, `on_present` only advances internal counters in dry-run mode. |
| `Textures` | `unverified` | `src/gfx/d3d11/texture_module.cpp`, `src/tex/texture_pack.cpp`; Wine smoke-tested with synthetic DDS, no real DS3 pack benchmark. |
| `Overlay` | `unverified` | `src/gfx/d3d11/overlay_module.cpp`, `src/gfx/fx/hud_overlay.cpp`; Wine smoke-tested, post-fix real Windows DS3 re-test pending. |
| `LabCapture` | `unverified` | `src/gfx/d3d11/lab_module.cpp`, `src/lab/{capture_schema,spike_classifier}.cpp`; unit-tested + Wine cross-compiled; P0 real DS3 captures pending. |
