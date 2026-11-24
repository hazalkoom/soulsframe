#include "lab/capture_schema.h"
#include "lab/spike_classifier.h"

#include <doctest/doctest.h>
#include <string>
#include <vector>

TEST_CASE("capture_schema serializes JSONL with schema=1 and escaped events") {
  sf::lab::FrameRecord rec{};
  rec.frame = 42U;
  rec.t_present_ns = 700000000ULL;
  rec.frame_ms = 24.5;
  rec.cpu_submit_ms = 4.25;
  rec.present_block_ms = 1.5;
  rec.gpu_ms = 22.1;
  rec.vram_used_mb = 1850.5;
  rec.vram_budget_mb = 2048.0;
  rec.new_shader_count = 2U;
  rec.mod_overhead_ms = 0.08;
  rec.governor_state = "off";
  rec.events = {"shader_compile", "quoted\"event"};

  const std::string line = sf::lab::serialize_frame_record_jsonl(rec);
  CHECK(line.find("\"schema\":1") != std::string::npos);
  CHECK(line.find("\"frame\":42") != std::string::npos);
  CHECK(line.find("\"gpu_ms\":22.100") != std::string::npos);
  CHECK(line.find("\"quoted\\\"event\"") != std::string::npos);
  CHECK(line.find('\n') == std::string::npos);
}

TEST_CASE("spike_classifier attributes B1 through B10_B11 causes accurately") {
  sf::lab::FrameRecord normal{};
  normal.frame_ms = 16.6;
  CHECK_FALSE(sf::lab::is_spike_frame(normal.frame_ms, 16.6));
  CHECK(sf::lab::classify_spike_frame(normal, 16.6) == sf::lab::SpikeCause::None);

  sf::lab::FrameRecord b4{};
  b4.frame_ms = 45.0;
  b4.create_shader_ms = 12.0;
  CHECK(sf::lab::classify_spike_frame(b4, 16.6) == sf::lab::SpikeCause::B4_ShaderCompile);

  sf::lab::FrameRecord b5{};
  b5.frame_ms = 32.0;
  b5.map_stall_ms = 5.5;
  CHECK(sf::lab::classify_spike_frame(b5, 16.6) == sf::lab::SpikeCause::B5_ResourceStall);

  sf::lab::FrameRecord b8{};
  b8.frame_ms = 38.0;
  b8.file_wait_ms = 14.0;
  CHECK(sf::lab::classify_spike_frame(b8, 16.6) == sf::lab::SpikeCause::B8_IoStall);

  sf::lab::FrameRecord b6{};
  b6.frame_ms = 30.0;
  b6.vram_used_mb = 2200.0;
  b6.vram_budget_mb = 2048.0;
  CHECK(sf::lab::classify_spike_frame(b6, 16.6) == sf::lab::SpikeCause::B6_VramOverflow);

  sf::lab::FrameRecord b1{};
  b1.frame_ms = 28.0;
  b1.gpu_ms = 26.0;
  CHECK(sf::lab::classify_spike_frame(b1, 16.6) == sf::lab::SpikeCause::B1_GpuBound);

  sf::lab::FrameRecord b9{};
  b9.frame_ms = 29.0;
  b9.present_block_ms = 15.0;
  b9.gpu_ms = 8.0;
  CHECK(sf::lab::classify_spike_frame(b9, 16.6) == sf::lab::SpikeCause::B9_PresentPacing);

  sf::lab::FrameRecord b2{};
  b2.frame_ms = 27.0;
  b2.cpu_submit_ms = 16.0;
  b2.gpu_ms = 9.0;
  CHECK(sf::lab::classify_spike_frame(b2, 16.6) == sf::lab::SpikeCause::B2_CpuSubmit);

  sf::lab::FrameRecord b3{};
  b3.frame_ms = 27.0;
  b3.cpu_submit_ms = 2.0;
  b3.gpu_ms = 8.0;
  CHECK(sf::lab::classify_spike_frame(b3, 16.6) == sf::lab::SpikeCause::B3_CpuLogic);

  sf::lab::FrameRecord b10{};
  b10.frame_ms = 27.0;
  b10.gpu_ms = 18.0;
  CHECK(sf::lab::classify_spike_frame(b10, 16.6) == sf::lab::SpikeCause::B10_11_OsOrThermal);
  CHECK(std::string(sf::lab::spike_cause_code(sf::lab::SpikeCause::B10_11_OsOrThermal)) ==
        "B10_B11");
}

TEST_CASE("classify_capture computes rolling median histogram") {
  std::vector<sf::lab::FrameRecord> frames(10U);
  for (size_t i = 0U; i < frames.size(); ++i) {
    frames[i].frame = i + 1U;
    frames[i].frame_ms = 16.5;
    frames[i].gpu_ms = 10.0;
  }
  frames[8].frame_ms = 35.0;
  frames[8].gpu_ms = 33.0;
  frames[9].frame_ms = 40.0;
  frames[9].create_shader_ms = 15.0;

  const auto hist = sf::lab::classify_capture(frames, 5U);
  CHECK(hist.total_frames == 10U);
  CHECK(hist.spike_frames == 2U);
  CHECK(hist.frames_over_16_7ms == 2U);
  CHECK(hist.count_for(sf::lab::SpikeCause::B1_GpuBound) == 1U);
  CHECK(hist.count_for(sf::lab::SpikeCause::B4_ShaderCompile) == 1U);
}
