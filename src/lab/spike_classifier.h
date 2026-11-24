#pragma once

#include "lab/capture_schema.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sf::lab {

/// Bottleneck classification codes from PLAN-v3 §2 and §6.3.
enum class SpikeCause : uint8_t {
  None = 0,
  B1_GpuBound = 1,
  B2_CpuSubmit = 2,
  B3_CpuLogic = 3,
  B4_ShaderCompile = 4,
  B5_ResourceStall = 5,
  B6_VramOverflow = 6,
  B8_IoStall = 7,
  B9_PresentPacing = 8,
  B10_11_OsOrThermal = 9,
};

/// Total number of `SpikeCause` enumerators.
inline constexpr size_t kSpikeCauseCount = 10U;

/// Returns the short canonical code string (e.g. `"B1"`, `"B4"`, `"B10_B11"`, `"NONE"`).
const char* spike_cause_code(SpikeCause cause) noexcept;

/// Configurable starting thresholds for spike detection and bottleneck attribution (PLAN-v3 §6.3).
struct SpikeThresholds {
  double median_multiplier = 1.5;
  double min_spike_ms = 20.0;
  double gpu_bound_ratio = 0.9;
  double shader_stall_ms = 2.0;
  double resource_stall_ms = 2.0;
  double io_stall_ms = 2.0;
  double present_block_ms = 8.0;
  double cpu_submit_ms = 8.0;
};

/// Returns true when `frame_ms > max(thresholds.median_multiplier * rolling_median_ms,
/// thresholds.min_spike_ms)`.
bool is_spike_frame(double frame_ms, double rolling_median_ms,
                    const SpikeThresholds& thresholds = {}) noexcept;

/// Attributes a single `FrameRecord` to its dominant bottleneck class when it qualifies as a spike.
SpikeCause classify_spike_frame(const FrameRecord& rec, double rolling_median_ms,
                                const SpikeThresholds& thresholds = {}) noexcept;

/// Summary histogram across a captured sequence of frames.
struct SpikeHistogram {
  uint64_t total_frames = 0;
  uint64_t spike_frames = 0;
  uint64_t frames_over_16_7ms = 0;
  std::array<uint64_t, kSpikeCauseCount> counts{};

  /// Returns recorded count for `cause`.
  uint64_t count_for(SpikeCause cause) const noexcept {
    return counts[static_cast<size_t>(cause)];
  }
};

/// Runs rolling-median spike detection and classification over `frames`.
SpikeHistogram classify_capture(const std::vector<FrameRecord>& frames, size_t rolling_window = 60U,
                                const SpikeThresholds& thresholds = {});

} // namespace sf::lab
