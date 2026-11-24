#!/usr/bin/env bash
set -euo pipefail

# 1. Ensure no forbidden game files or large binaries are tracked in git.
bad=$(git ls-files | grep -Ei '\.(exe|dll|bdt|bhd|dcx|tpf|bnd|fxr|zip)$' || true)
if [ -n "$bad" ]; then
  echo "Forbidden binary/game files tracked:"
  echo "$bad"
  exit 1
fi

big=$(git ls-files -z | xargs -0 du -k | awk '$1 > 5120 {print $2}')
if [ -n "$big" ]; then
  echo "Tracked files over 5 MB:"
  echo "$big"
  exit 1
fi

# 2. Enforce pure-C++ layering boundary: pure modules must never include <windows.h> or D3D11.
pure_files=(
  src/core/config.h
  src/core/config.cpp
  src/core/config_diagnostics.h
  src/core/config_diagnostics.cpp
  src/core/module.h
  src/core/module_registry.h
  src/core/module_registry.cpp
  src/core/offline_guard.h
  src/core/offline_guard.cpp
  src/core/runtime_controls.h
  src/core/runtime_controls.cpp
  src/core/sha256.h
  src/core/sha256.cpp
  src/core/version.h
  src/games/ds3/profile.h
  src/games/ds3/profile.cpp
  src/games/ds3/render.h
  src/games/ds3/render.cpp
  src/games/ds3/sig_db.h
  src/games/ds3/sig_db.cpp
  src/gfx/fx/fsr1_math.h
  src/gfx/fx/fsr1_math.cpp
  src/gfx/fx/hud_overlay.h
  src/gfx/fx/hud_overlay.cpp
  src/hooks/sigscan.h
  src/hooks/sigscan.cpp
  src/lab/capture_schema.h
  src/lab/capture_schema.cpp
  src/lab/spike_classifier.h
  src/lab/spike_classifier.cpp
  src/probe/gpu_join.h
  src/probe/gpu_join.cpp
  src/probe/jsonl_writer.h
  src/probe/jsonl_writer.cpp
  src/probe/pe_dump.h
  src/probe/pe_dump.cpp
  src/probe/trace_types.h
  src/probe/trace_types.cpp
  src/tex/content_hash.h
  src/tex/content_hash.cpp
  src/tex/texture_pack.h
  src/tex/texture_pack.cpp
  src/timing/fixed_step.h
  src/timing/fixed_step.cpp
  src/timing/frame_pacer.h
  src/timing/frame_pacer.cpp
  src/timing/frame_stats.h
  src/timing/frame_stats.cpp
  src/timing/gpu_timing.h
  src/timing/gpu_timing.cpp
  src/timing/present_policy.h
  src/timing/present_policy.cpp
)

for f in "${pure_files[@]}"; do
  if grep -Eqi '#\s*include\s*[<"](windows|d3d11|dxgi)\.h[>"]' "$f"; then
    echo "Layering violation: pure module $f includes Win32/D3D11 headers!"
    exit 1
  fi
done

# 3. Verify offline-only safety default in template config and presets.
template_files=(config/soulsframe.toml.example)
if compgen -G "config/presets/*.toml" >/dev/null; then
  for preset in config/presets/*.toml; do
    template_files+=("$preset")
  done
fi
for tmpl in "${template_files[@]}"; do
  if ! grep -Eq '^\s*offline_acknowledged\s*=\s*false\b' "$tmpl"; then
    echo "Safety violation: $tmpl must default offline_acknowledged = false!"
    exit 1
  fi
  if grep -Eq '^\s*offline_acknowledged\s*=\s*true\b' "$tmpl"; then
    echo "Safety violation: $tmpl must never default offline_acknowledged = true!"
    exit 1
  fi
done

# 4. Enforce game offsets isolation: no hardcoded x64 image base RVAs outside src/games/ds3/.
rva_leaks=$(grep -rnE '0x14[0-9a-fA-F]{7}' src/ --exclude-dir=ds3 || true)
if [ -n "$rva_leaks" ]; then
  echo "Offsets isolation violation: hardcoded DS3 VA outside src/games/ds3/:"
  echo "$rva_leaks"
  exit 1
fi

# 5. Verify pinned FetchContent tags in cmake/deps.cmake and THIRD_PARTY_LICENSES.txt coverage.
while IFS= read -r dep; do
  if ! grep -qi "$dep" THIRD_PARTY_LICENSES.txt; then
    echo "License ledger missing third-party dependency: $dep"
    exit 1
  fi
done < <(sed -nE 's/^\s*FetchContent_Declare\(([^[:space:])]+).*/\1/p' cmake/deps.cmake)

while IFS= read -r tag; do
  if [[ ! "$tag" =~ ^v[0-9] && ! "$tag" =~ ^[0-9a-fA-F]{40}$ ]]; then
    echo "Unpinned or non-version GIT_TAG in cmake/deps.cmake: $tag"
    exit 1
  fi
done < <(sed -nE 's/^\s*GIT_TAG\s+([^[:space:]]+).*/\1/p' cmake/deps.cmake)

# 6. Verify every public header in src/ has at least one /// docstring comment.
missing_docs=""
while IFS= read -r hdr; do
  if ! grep -q '///' "$hdr"; then
    missing_docs+="$hdr"$'\n'
  fi
done < <(find src -name '*.h' | sort)
if [ -n "$missing_docs" ]; then
  echo "Headers missing /// docstrings:"
  echo "$missing_docs"
  exit 1
fi

# 7. Verify repository security policy, HTTPS-only dependencies, and PE mitigations.
if [ ! -f SECURITY.md ]; then
  echo "Security guard failed: SECURITY.md is missing."
  exit 1
fi

while IFS= read -r repo; do
  if [[ ! "$repo" =~ ^https:// ]]; then
    echo "Security guard failed: non-HTTPS GIT_REPOSITORY in cmake/deps.cmake: $repo"
    exit 1
  fi
done < <(sed -nE 's/^\s*GIT_REPOSITORY\s+([^[:space:]]+).*/\1/p' cmake/deps.cmake)

for flag in --dynamicbase --high-entropy-va --nxcompat; do
  if ! grep -q -- "$flag" CMakeLists.txt; then
    echo "Security guard failed: missing PE hardening linker flag $flag in CMakeLists.txt"
    exit 1
  fi
done

echo "All repository guards passed."
