#include "lab/spike_classifier.h"

#include <algorithm>
#include <vector>

namespace sf::lab {

namespace {

double compute_median(std::vector<double> vals) {
  if (vals.empty()) {
    return 0.0;
  }
  const size_t mid = vals.size() / 2U;
  std::nth_element(vals.begin(), vals.begin() + static_cast<std::ptrdiff_t>(mid), vals.end());
  return vals[mid];
}

} // namespace

const char* spike_cause_code(SpikeCause cause) noexcept {
  switch (cause) {
  case SpikeCause::None:
    return "NONE";
  case SpikeCause::B1_GpuBound:
    return "B1";
  case SpikeCause::B2_CpuSubmit:
    return "B2";
  case SpikeCause::B3_CpuLogic:
    return "B3";
  case SpikeCause::B4_ShaderCompile:
    return "B4";
  case SpikeCause::B5_ResourceStall:
    return "B5";
  case SpikeCause::B6_VramOverflow:
    return "B6";
  case SpikeCause::B8_IoStall:
    return "B8";
  case SpikeCause::B9_PresentPacing:
    return "B9";
  case SpikeCause::B10_11_OsOrThermal:
    return "B10_B11";
  }
  return "NONE";
}

bool is_spike_frame(double frame_ms, double rolling_median_ms,
                    const SpikeThresholds& thresholds) noexcept {
  const double gate = std::max(thresholds.median_multiplier * rolling_median_ms,
                               thresholds.min_spike_ms);
  return frame_ms > gate;
}

SpikeCause classify_spike_frame(const FrameRecord& rec, double rolling_median_ms,
                                const SpikeThresholds& thresholds) noexcept {
  if (!is_spike_frame(rec.frame_ms, rolling_median_ms, thresholds)) {
    return SpikeCause::None;
  }

  if (rec.create_shader_ms > thresholds.shader_stall_ms) {
    return SpikeCause::B4_ShaderCompile;
  }
  if (rec.create_resource_ms > thresholds.resource_stall_ms ||
      rec.map_stall_ms > thresholds.resource_stall_ms) {
    return SpikeCause::B5_ResourceStall;
  }
  if (rec.file_wait_ms > thresholds.io_stall_ms) {
    return SpikeCause::B8_IoStall;
  }
  if (rec.vram_budget_mb > 0.0 && rec.vram_used_mb > rec.vram_budget_mb) {
    return SpikeCause::B6_VramOverflow;
  }
  if (rec.gpu_ms >= 0.0 && rec.gpu_ms >= (thresholds.gpu_bound_ratio * rec.frame_ms)) {
    return SpikeCause::B1_GpuBound;
  }
  if (rec.present_block_ms >= thresholds.present_block_ms &&
      (rec.gpu_ms < 0.0 || rec.gpu_ms < (0.5 * rec.frame_ms))) {
    return SpikeCause::B9_PresentPacing;
  }
  if (rec.cpu_submit_ms >= thresholds.cpu_submit_ms) {
    return SpikeCause::B2_CpuSubmit;
  }
  if (rec.gpu_ms >= 0.0 && rec.gpu_ms < (0.5 * rec.frame_ms)) {
    return SpikeCause::B3_CpuLogic;
  }
  return SpikeCause::B10_11_OsOrThermal;
}

SpikeHistogram classify_capture(const std::vector<FrameRecord>& frames, size_t rolling_window,
                                const SpikeThresholds& thresholds) {
  SpikeHistogram hist{};
  const size_t win = std::max<size_t>(1U, rolling_window);
  std::vector<double> window_vals;
  window_vals.reserve(win);

  for (size_t i = 0U; i < frames.size(); ++i) {
    const FrameRecord& rec = frames[i];
    ++hist.total_frames;
    if (rec.frame_ms > 16.7) {
      ++hist.frames_over_16_7ms;
    }

    const size_t start = (i > win) ? (i - win) : 0U;
    window_vals.clear();
    for (size_t j = start; j < i; ++j) {
      window_vals.push_back(frames[j].frame_ms);
    }
    const double median = window_vals.empty() ? rec.frame_ms : compute_median(window_vals);

    const SpikeCause cause = classify_spike_frame(rec, median, thresholds);
    ++hist.counts[static_cast<size_t>(cause)];
    if (cause != SpikeCause::None) {
      ++hist.spike_frames;
    }
  }
  return hist;
}

} // namespace sf::lab
