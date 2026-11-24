#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sf::lab {

/// Per-frame Capture Schema v1 record (PLAN-v3 §6.2) emitted as one JSONL line.
/// Pure C++ data structure: never includes Win32 or D3D11 headers.
struct FrameRecord {
  uint64_t frame = 0;
  uint64_t t_present_ns = 0;
  double frame_ms = 0.0;
  double cpu_submit_ms = 0.0;
  double present_block_ms = 0.0;
  double gpu_ms = -1.0;
  double create_shader_ms = 0.0;
  double create_resource_ms = 0.0;
  double map_stall_ms = 0.0;
  double file_wait_ms = 0.0;
  double vram_used_mb = 0.0;
  double vram_budget_mb = 0.0;
  uint32_t new_shader_count = 0;
  uint32_t new_resource_count = 0;
  double mod_overhead_ms = 0.0;
  std::string governor_state = "off";
  std::vector<std::string> events;
};

/// Serializes a `FrameRecord` into one newline-free JSON object string for JSONL output.
std::string serialize_frame_record_jsonl(const FrameRecord& rec);

} // namespace sf::lab
