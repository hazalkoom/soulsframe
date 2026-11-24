#include "core/config.h"

#include "core/runtime_controls.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <span>
#include <sstream>
// Upstream toml++ v3.4.0 triggers an internal debug assertion on invalid bare key starts inside
// malformed table headers (e.g. `[%...]`) before reaching its own parse-error branch. Disabling
// internal asserts delegates cleanly to toml::parse_error instead of aborting.
#define TOML_ASSERT(expr) static_assert(true)
#include <toml++/toml.hpp>
#include <utility>

namespace sf {

Config Config::defaults() {
  return Config{};
}

namespace {

void warn_unknown_keys(const toml::table& tbl, std::string_view prefix,
                       std::span<const std::string_view> allowed,
                       std::vector<std::string>& warnings) {
  for (const auto& [k, _] : tbl) {
    const std::string_view key_sv = k.str();
    if (std::ranges::find(allowed, key_sv) == allowed.end()) {
      warnings.emplace_back("Unknown config key: " + std::string(prefix) + std::string(key_sv));
    }
  }
}

void read_bool_key(const toml::table& tbl, std::string_view key, std::string_view full_name,
                   bool& target, std::vector<std::string>& warnings) {
  if (auto v = tbl[key].value<bool>()) {
    target = *v;
  } else if (tbl.contains(key)) {
    warnings.emplace_back(std::string(full_name) + " must be boolean; using default");
  }
}

void read_clamped_u32(const toml::table& tbl, std::string_view key, std::string_view full_name,
                      uint32_t min_val, uint32_t max_val, uint32_t& target,
                      std::vector<std::string>& warnings) {
  if (auto v = tbl[key].value<int64_t>()) {
    if (std::cmp_less(*v, min_val)) {
      target = min_val;
      warnings.emplace_back(std::string(full_name) + " clamped to " + std::to_string(min_val));
    } else if (std::cmp_greater(*v, max_val)) {
      target = max_val;
      warnings.emplace_back(std::string(full_name) + " clamped to " + std::to_string(max_val));
    } else {
      target = static_cast<uint32_t>(*v);
    }
  } else if (tbl.contains(key)) {
    warnings.emplace_back(std::string(full_name) + " must be integer; using default");
  }
}

void read_safe_filename(const toml::table& tbl, std::string_view key, std::string_view full_name,
                        std::string& target, std::vector<std::string>& warnings) {
  if (auto v = tbl[key].value<std::string>()) {
    if (v->empty() || v->find("..") != std::string::npos) {
      warnings.emplace_back(std::string(full_name) + " invalid or unsafe; using default");
    } else {
      target = *v;
    }
  } else if (tbl.contains(key)) {
    warnings.emplace_back(std::string(full_name) + " must be string; using default");
  }
}

void read_hotkey_key(const toml::table& tbl, std::string_view key, std::string_view full_name,
                     std::string& target, std::vector<std::string>& warnings) {
  if (auto v = tbl[key].value<std::string>()) {
    if (is_valid_hotkey_name(*v)) {
      target = *v;
    } else {
      warnings.emplace_back(std::string(full_name) + " invalid hotkey ('" + *v + "'); using '" +
                            target + "'");
    }
  } else if (tbl.contains(key)) {
    warnings.emplace_back(std::string(full_name) + " must be string; using default");
  }
}

} // namespace

ConfigParseResult parse_config_toml(std::string_view toml_text) {
  ConfigParseResult out;
  out.config = Config::defaults();

  // Strip optional UTF-8 BOM and reject control/non-ASCII bytes before calling toml++ so
  // malformed binary inputs cannot hit upstream unicode bitmask/parser invariants.
  if (toml_text.size() >= 3 && static_cast<unsigned char>(toml_text[0]) == 0xEFU &&
      static_cast<unsigned char>(toml_text[1]) == 0xBBU &&
      static_cast<unsigned char>(toml_text[2]) == 0xBFU) {
    toml_text.remove_prefix(3);
  }
  const bool has_disallowed = std::ranges::any_of(toml_text, [](unsigned char ch) {
    return (ch < 0x20U && ch != '\t' && ch != '\n' && ch != '\r') || ch >= 0x7FU;
  });
  if (has_disallowed) {
    out.parsed_ok = false;
    out.warnings.emplace_back(
        "TOML parse error: unsupported control or non-ASCII byte is not allowed");
    return out;
  }

  toml::table root;
  try {
    root = toml::parse(toml_text);
  } catch (const toml::parse_error& err) {
    out.parsed_ok = false;
    out.warnings.emplace_back(std::string("TOML parse error: ") + std::string(err.description()));
    return out;
  }

  constexpr std::array<std::string_view, 11> kRootKeys = {
      "general",    "present",  "modules", "probe",   "particles", "upscaler",
      "fps_unlock", "textures", "overlay", "hotkeys", "lab"};
  warn_unknown_keys(root, "", kRootKeys, out.warnings);

  if (auto* gen = root["general"].as_table()) {
    constexpr std::array<std::string_view, 3> kGenKeys = {"offline_acknowledged", "mod_enabled",
                                                          "log_level"};
    warn_unknown_keys(*gen, "general.", kGenKeys, out.warnings);

    read_bool_key(*gen, "offline_acknowledged", "general.offline_acknowledged",
                  out.config.general.offline_acknowledged, out.warnings);
    read_bool_key(*gen, "mod_enabled", "general.mod_enabled", out.config.general.mod_enabled,
                  out.warnings);

    if (auto v = (*gen)["log_level"].value<std::string>()) {
      if (*v == "debug" || *v == "info" || *v == "warn" || *v == "error") {
        out.config.general.log_level = *v;
      } else {
        out.warnings.emplace_back("general.log_level invalid ('" + *v + "'); using 'info'");
      }
    } else if (gen->contains("log_level")) {
      out.warnings.emplace_back("general.log_level must be string; using default");
    }
  }

  if (auto* pres = root["present"].as_table()) {
    constexpr std::array<std::string_view, 2> kPresKeys = {"mode", "max_fps"};
    warn_unknown_keys(*pres, "present.", kPresKeys, out.warnings);

    if (auto v = (*pres)["mode"].value<std::string>()) {
      if (*v == "game" || *v == "flip") {
        out.config.present.mode = *v;
      } else {
        out.warnings.emplace_back("present.mode invalid ('" + *v + "'); using 'game'");
      }
    } else if (pres->contains("mode")) {
      out.warnings.emplace_back("present.mode must be string; using default");
    }

    read_clamped_u32(*pres, "max_fps", "present.max_fps", 0U, 360U, out.config.present.max_fps,
                     out.warnings);
  }

  if (auto* mods = root["modules"].as_table()) {
    constexpr std::array<std::string_view, 9> kModKeys = {
        "frame_telemetry", "presentation", "probe_tracer", "particles",  "upscaler",
        "fps_unlock",      "textures",     "overlay",      "lab_capture"};
    warn_unknown_keys(*mods, "modules.", kModKeys, out.warnings);

    read_bool_key(*mods, "frame_telemetry", "modules.frame_telemetry",
                  out.config.modules.frame_telemetry, out.warnings);
    read_bool_key(*mods, "presentation", "modules.presentation", out.config.modules.presentation,
                  out.warnings);
    read_bool_key(*mods, "probe_tracer", "modules.probe_tracer", out.config.modules.probe_tracer,
                  out.warnings);
    read_bool_key(*mods, "particles", "modules.particles", out.config.modules.particles,
                  out.warnings);
    read_bool_key(*mods, "upscaler", "modules.upscaler", out.config.modules.upscaler, out.warnings);
    read_bool_key(*mods, "fps_unlock", "modules.fps_unlock", out.config.modules.fps_unlock,
                  out.warnings);
    read_bool_key(*mods, "textures", "modules.textures", out.config.modules.textures, out.warnings);
    read_bool_key(*mods, "overlay", "modules.overlay", out.config.modules.overlay, out.warnings);
    read_bool_key(*mods, "lab_capture", "modules.lab_capture", out.config.modules.lab_capture,
                  out.warnings);
  }

  if (auto* part = root["particles"].as_table()) {
    constexpr std::array<std::string_view, 4> kParticleKeys = {
        "mode", "scale_percent", "max_instances_per_draw", "max_draws_per_frame"};
    warn_unknown_keys(*part, "particles.", kParticleKeys, out.warnings);

    if (auto v = (*part)["mode"].value<std::string>()) {
      if (*v == "auto" || *v == "throttle" || *v == "half_res") {
        out.config.particles.mode = *v;
      } else {
        out.warnings.emplace_back("particles.mode invalid ('" + *v + "'); using 'auto'");
      }
    } else if (part->contains("mode")) {
      out.warnings.emplace_back("particles.mode must be string; using default");
    }

    read_clamped_u32(*part, "scale_percent", "particles.scale_percent", 25U, 100U,
                     out.config.particles.scale_percent, out.warnings);
    read_clamped_u32(*part, "max_instances_per_draw", "particles.max_instances_per_draw", 0U, 4096U,
                     out.config.particles.max_instances_per_draw, out.warnings);
    read_clamped_u32(*part, "max_draws_per_frame", "particles.max_draws_per_frame", 0U, 16384U,
                     out.config.particles.max_draws_per_frame, out.warnings);
  }

  if (auto* up = root["upscaler"].as_table()) {
    constexpr std::array<std::string_view, 4> kUpscalerKeys = {"mode", "preset", "scale_percent",
                                                               "sharpness_percent"};
    warn_unknown_keys(*up, "upscaler.", kUpscalerKeys, out.warnings);

    if (auto v = (*up)["mode"].value<std::string>()) {
      if (*v == "none" || *v == "bilinear" || *v == "fsr1" || *v == "rcas_only") {
        out.config.upscaler.mode = *v;
      } else {
        out.warnings.emplace_back("upscaler.mode invalid ('" + *v + "'); using 'fsr1'");
      }
    } else if (up->contains("mode")) {
      out.warnings.emplace_back("upscaler.mode must be string; using default");
    }

    if (auto v = (*up)["preset"].value<std::string>()) {
      if (*v == "native" || *v == "ultra_quality" || *v == "quality" || *v == "balanced" ||
          *v == "performance" || *v == "custom") {
        out.config.upscaler.preset = *v;
      } else {
        out.warnings.emplace_back("upscaler.preset invalid ('" + *v + "'); using 'custom'");
      }
    } else if (up->contains("preset")) {
      out.warnings.emplace_back("upscaler.preset must be string; using default");
    }

    read_clamped_u32(*up, "scale_percent", "upscaler.scale_percent", 50U, 100U,
                     out.config.upscaler.scale_percent, out.warnings);
    read_clamped_u32(*up, "sharpness_percent", "upscaler.sharpness_percent", 0U, 100U,
                     out.config.upscaler.sharpness_percent, out.warnings);
  }

  if (auto* fu = root["fps_unlock"].as_table()) {
    constexpr std::array<std::string_view, 4> kFpsUnlockKeys = {"strategy", "target_fps",
                                                                "sim_tick_hz", "max_substeps"};
    warn_unknown_keys(*fu, "fps_unlock.", kFpsUnlockKeys, out.warnings);

    if (auto v = (*fu)["strategy"].value<std::string>()) {
      if (*v == "fixed_step" || *v == "camera_only" || *v == "variable_dt") {
        out.config.fps_unlock.strategy = *v;
      } else {
        out.warnings.emplace_back("fps_unlock.strategy invalid ('" + *v + "'); using 'fixed_step'");
      }
    } else if (fu->contains("strategy")) {
      out.warnings.emplace_back("fps_unlock.strategy must be string; using default");
    }

    read_clamped_u32(*fu, "target_fps", "fps_unlock.target_fps", 60U, 360U,
                     out.config.fps_unlock.target_fps, out.warnings);
    read_clamped_u32(*fu, "sim_tick_hz", "fps_unlock.sim_tick_hz", 30U, 120U,
                     out.config.fps_unlock.sim_tick_hz, out.warnings);
    read_clamped_u32(*fu, "max_substeps", "fps_unlock.max_substeps", 1U, 8U,
                     out.config.fps_unlock.max_substeps, out.warnings);
  }

  if (auto* tx = root["textures"].as_table()) {
    constexpr std::array<std::string_view, 3> kTexKeys = {"pack_dir", "max_pack_mb", "dump_keys"};
    warn_unknown_keys(*tx, "textures.", kTexKeys, out.warnings);
    read_safe_filename(*tx, "pack_dir", "textures.pack_dir", out.config.textures.pack_dir,
                       out.warnings);
    read_clamped_u32(*tx, "max_pack_mb", "textures.max_pack_mb", 16U, 4096U,
                     out.config.textures.max_pack_mb, out.warnings);
    read_bool_key(*tx, "dump_keys", "textures.dump_keys", out.config.textures.dump_keys,
                  out.warnings);
  }

  if (auto* ov = root["overlay"].as_table()) {
    constexpr std::array<std::string_view, 5> kOverlayKeys = {"show_fps", "show_status", "position",
                                                              "scale", "opacity_percent"};
    warn_unknown_keys(*ov, "overlay.", kOverlayKeys, out.warnings);
    read_bool_key(*ov, "show_fps", "overlay.show_fps", out.config.overlay.show_fps, out.warnings);
    read_bool_key(*ov, "show_status", "overlay.show_status", out.config.overlay.show_status,
                  out.warnings);

    if (auto v = (*ov)["position"].value<std::string>()) {
      if (*v == "top_left" || *v == "top_right" || *v == "bottom_left" || *v == "bottom_right") {
        out.config.overlay.position = *v;
      } else {
        out.warnings.emplace_back("overlay.position invalid ('" + *v + "'); using 'top_left'");
      }
    } else if (ov->contains("position")) {
      out.warnings.emplace_back("overlay.position must be string; using default");
    }

    read_clamped_u32(*ov, "scale", "overlay.scale", 1U, 4U, out.config.overlay.scale, out.warnings);
    read_clamped_u32(*ov, "opacity_percent", "overlay.opacity_percent", 0U, 100U,
                     out.config.overlay.opacity_percent, out.warnings);
  }

  if (auto* hk = root["hotkeys"].as_table()) {
    constexpr std::array<std::string_view, 6> kHotkeyKeys = {
        "enabled",         "toggle_overlay",   "toggle_mod",
        "toggle_upscaler", "toggle_particles", "toggle_frame_cap"};
    warn_unknown_keys(*hk, "hotkeys.", kHotkeyKeys, out.warnings);
    read_bool_key(*hk, "enabled", "hotkeys.enabled", out.config.hotkeys.enabled, out.warnings);
    read_hotkey_key(*hk, "toggle_overlay", "hotkeys.toggle_overlay",
                    out.config.hotkeys.toggle_overlay, out.warnings);
    read_hotkey_key(*hk, "toggle_mod", "hotkeys.toggle_mod", out.config.hotkeys.toggle_mod,
                    out.warnings);
    read_hotkey_key(*hk, "toggle_upscaler", "hotkeys.toggle_upscaler",
                    out.config.hotkeys.toggle_upscaler, out.warnings);
    read_hotkey_key(*hk, "toggle_particles", "hotkeys.toggle_particles",
                    out.config.hotkeys.toggle_particles, out.warnings);
    read_hotkey_key(*hk, "toggle_frame_cap", "hotkeys.toggle_frame_cap",
                    out.config.hotkeys.toggle_frame_cap, out.warnings);
  }

  if (auto* prb = root["probe"].as_table()) {
    constexpr std::array<std::string_view, 6> kProbeKeys = {"capture_frames",  "output_file",
                                                            "trace_resources", "gpu_timing",
                                                            "dump_module",     "dump_file"};
    warn_unknown_keys(*prb, "probe.", kProbeKeys, out.warnings);

    read_clamped_u32(*prb, "capture_frames", "probe.capture_frames", 1U, 36000U,
                     out.config.probe.capture_frames, out.warnings);
    read_bool_key(*prb, "trace_resources", "probe.trace_resources",
                  out.config.probe.trace_resources, out.warnings);
    read_bool_key(*prb, "gpu_timing", "probe.gpu_timing", out.config.probe.gpu_timing,
                  out.warnings);
    read_bool_key(*prb, "dump_module", "probe.dump_module", out.config.probe.dump_module,
                  out.warnings);
    read_safe_filename(*prb, "output_file", "probe.output_file", out.config.probe.output_file,
                       out.warnings);
    read_safe_filename(*prb, "dump_file", "probe.dump_file", out.config.probe.dump_file,
                       out.warnings);
  }

  if (auto* lb = root["lab"].as_table()) {
    constexpr std::array<std::string_view, 4> kLabKeys = {"output_file", "capture_frames",
                                                          "gpu_timing", "dump_frame"};
    warn_unknown_keys(*lb, "lab.", kLabKeys, out.warnings);
    read_safe_filename(*lb, "output_file", "lab.output_file", out.config.lab.output_file,
                       out.warnings);
    read_clamped_u32(*lb, "capture_frames", "lab.capture_frames", 0U, 108000U,
                     out.config.lab.capture_frames, out.warnings);
    read_bool_key(*lb, "gpu_timing", "lab.gpu_timing", out.config.lab.gpu_timing, out.warnings);
    read_clamped_u32(*lb, "dump_frame", "lab.dump_frame", 0U, 108000U, out.config.lab.dump_frame,
                     out.warnings);
  }

  return out;
}

ConfigParseResult load_config_file(const std::string& path) {
  std::ifstream ifs(path);
  if (!ifs.is_open()) {
    ConfigParseResult res;
    res.config = Config::defaults();
    res.warnings.push_back("Config file not found ('" + path + "'); using defaults");
    return res;
  }
  std::ostringstream ss;
  ss << ifs.rdbuf();
  return parse_config_toml(ss.str());
}

} // namespace sf
