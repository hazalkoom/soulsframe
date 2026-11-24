#include "lab/capture_schema.h"

#include <array>
#include <cstdio>
#include <string_view>

namespace sf::lab {

namespace {

void append_json_escaped(std::string& out, std::string_view sv) {
  out.push_back('"');
  for (const unsigned char c : sv) {
    switch (c) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (c < 0x20U) {
        std::array<char, 8> esc{};
        std::snprintf(esc.data(), esc.size(), "\\u%04x", static_cast<unsigned>(c));
        out += esc.data();
      } else {
        out.push_back(static_cast<char>(c));
      }
      break;
    }
  }
  out.push_back('"');
}

} // namespace

std::string serialize_frame_record_jsonl(const FrameRecord& rec) {
  std::array<char, 512> buf{};
  std::snprintf(buf.data(), buf.size(),
                "{\"schema\":1,\"frame\":%llu,\"t_present_ns\":%llu,"
                "\"frame_ms\":%.3f,\"cpu_submit_ms\":%.3f,\"present_block_ms\":%.3f,"
                "\"gpu_ms\":%.3f,\"create_shader_ms\":%.3f,\"create_resource_ms\":%.3f,"
                "\"map_stall_ms\":%.3f,\"file_wait_ms\":%.3f,"
                "\"vram_used_mb\":%.2f,\"vram_budget_mb\":%.2f,"
                "\"new_shader_count\":%u,\"new_resource_count\":%u,"
                "\"mod_overhead_ms\":%.4f,",
                static_cast<unsigned long long>(rec.frame),
                static_cast<unsigned long long>(rec.t_present_ns), rec.frame_ms, rec.cpu_submit_ms,
                rec.present_block_ms, rec.gpu_ms, rec.create_shader_ms, rec.create_resource_ms,
                rec.map_stall_ms, rec.file_wait_ms, rec.vram_used_mb, rec.vram_budget_mb,
                rec.new_shader_count, rec.new_resource_count, rec.mod_overhead_ms);

  std::string out{buf.data()};
  out += "\"governor_state\":";
  append_json_escaped(out, rec.governor_state.empty() ? "off" : rec.governor_state);
  out += ",\"events\":[";
  for (size_t i = 0U; i < rec.events.size(); ++i) {
    if (i > 0U) {
      out.push_back(',');
    }
    append_json_escaped(out, rec.events[i]);
  }
  out += "]}";
  return out;
}

} // namespace sf::lab
