#include "gfx/d3d11/lab_module.h"

#include "core/log.h"
#include "gfx/d3d11/d3d11_helpers.h"
#include "lab/capture_schema.h"

#include <d3d11.h>
#include <dxgi1_4.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace sf::gfx {

namespace {

uint32_t crc32_bytes(const uint8_t* data, size_t len) noexcept {
  uint32_t crc = 0xFFFFFFFFU;
  for (size_t i = 0U; i < len; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit) {
      const uint32_t mask = (crc & 1U) != 0U ? 0xEDB88320U : 0U;
      crc = (crc >> 1U) ^ mask;
    }
  }
  return crc ^ 0xFFFFFFFFU;
}

uint32_t adler32_bytes(const uint8_t* data, size_t len) noexcept {
  uint32_t a = 1U;
  uint32_t b = 0U;
  constexpr uint32_t kMod = 65521U;
  for (size_t i = 0U; i < len; ++i) {
    a = (a + data[i]) % kMod;
    b = (b + a) % kMod;
  }
  return (b << 16U) | a;
}

void push_be32(std::vector<uint8_t>& out, uint32_t val) {
  out.push_back(static_cast<uint8_t>((val >> 24U) & 0xFFU));
  out.push_back(static_cast<uint8_t>((val >> 16U) & 0xFFU));
  out.push_back(static_cast<uint8_t>((val >> 8U) & 0xFFU));
  out.push_back(static_cast<uint8_t>(val & 0xFFU));
}

void push_png_chunk(std::vector<uint8_t>& out, const char tag[4],
                    const std::vector<uint8_t>& body) {
  push_be32(out, static_cast<uint32_t>(body.size()));
  const size_t crc_start = out.size();
  out.push_back(static_cast<uint8_t>(tag[0]));
  out.push_back(static_cast<uint8_t>(tag[1]));
  out.push_back(static_cast<uint8_t>(tag[2]));
  out.push_back(static_cast<uint8_t>(tag[3]));
  out.insert(out.end(), body.begin(), body.end());
  const uint32_t crc = crc32_bytes(out.data() + crc_start, out.size() - crc_start);
  push_be32(out, crc);
}

bool write_uncompressed_rgb_png(const std::string& path, uint32_t w, uint32_t h,
                                const std::vector<uint8_t>& rgb) {
  if (w == 0U || h == 0U || rgb.size() < static_cast<size_t>(w) * h * 3U) {
    return false;
  }

  const size_t raw_stride = 1U + static_cast<size_t>(w) * 3U;
  std::vector<uint8_t> raw(raw_stride * h, 0U);
  for (uint32_t y = 0U; y < h; ++y) {
    const size_t dst = static_cast<size_t>(y) * raw_stride;
    const size_t src = static_cast<size_t>(y) * w * 3U;
    raw[dst] = 0U;
    std::memcpy(raw.data() + dst + 1U, rgb.data() + src, static_cast<size_t>(w) * 3U);
  }

  // Wrap raw scanlines in valid zlib stored-deflate blocks (max 65535 bytes/block).
  std::vector<uint8_t> zlib_stream;
  zlib_stream.reserve(raw.size() + 64U);
  zlib_stream.push_back(0x78U);
  zlib_stream.push_back(0x01U);

  size_t off = 0U;
  while (off < raw.size()) {
    const size_t chunk = std::min<size_t>(65535U, raw.size() - off);
    const bool final_blk = (off + chunk) >= raw.size();
    zlib_stream.push_back(final_blk ? 0x01U : 0x00U);
    const auto len16 = static_cast<uint16_t>(chunk);
    const auto nlen16 = static_cast<uint16_t>(~len16);
    zlib_stream.push_back(static_cast<uint8_t>(len16 & 0xFFU));
    zlib_stream.push_back(static_cast<uint8_t>((len16 >> 8U) & 0xFFU));
    zlib_stream.push_back(static_cast<uint8_t>(nlen16 & 0xFFU));
    zlib_stream.push_back(static_cast<uint8_t>((nlen16 >> 8U) & 0xFFU));
    zlib_stream.insert(zlib_stream.end(), raw.begin() + static_cast<std::ptrdiff_t>(off),
                       raw.begin() + static_cast<std::ptrdiff_t>(off + chunk));
    off += chunk;
  }
  push_be32(zlib_stream, adler32_bytes(raw.data(), raw.size()));

  std::vector<uint8_t> png = {0x89U, 0x50U, 0x4EU, 0x47U, 0x0DU, 0x0AU, 0x1AU, 0x0AU};
  std::vector<uint8_t> ihdr;
  push_be32(ihdr, w);
  push_be32(ihdr, h);
  ihdr.push_back(8U);
  ihdr.push_back(2U);
  ihdr.push_back(0U);
  ihdr.push_back(0U);
  ihdr.push_back(0U);
  push_png_chunk(png, "IHDR", ihdr);
  push_png_chunk(png, "IDAT", zlib_stream);
  push_png_chunk(png, "IEND", {});

  std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
  if (!ofs.is_open()) {
    return false;
  }
  ofs.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
  return ofs.good();
}

struct GpuStampSlot {
  ID3D11Query* disjoint = nullptr;
  ID3D11Query* begin = nullptr;
  ID3D11Query* end = nullptr;
  bool in_flight = false;

  void release() noexcept {
    safe_release(end);
    safe_release(begin);
    safe_release(disjoint);
    in_flight = false;
  }
};

struct DumpJob {
  uint64_t frame = 0;
  uint32_t width = 0;
  uint32_t height = 0;
  std::vector<uint8_t> rgb;
};

} // namespace

struct LabModule::Impl {
  std::string output_dir;
  sf::Config::Lab cfg{};
  bool active = false;
  bool frame_dump_done = false;
  uint64_t frames_written = 0;
  uint64_t qpc_freq = 1'000'000ULL;
  uint64_t start_qpc = 0ULL;

  double last_vram_used_mb = 0.0;
  double last_vram_budget_mb = 0.0;

  ID3D11Device* device = nullptr;
  std::array<GpuStampSlot, 4> gpu_slots{};
  size_t slot_cursor = 0;

  std::mutex mu;
  std::condition_variable cv;
  bool stop_worker = false;
  std::deque<std::string> line_queue;
  std::deque<DumpJob> dump_queue;
  std::thread worker;

  void release_gpu() noexcept {
    for (auto& s : gpu_slots) {
      s.release();
    }
    safe_release(device);
  }

  void ensure_gpu(ID3D11Device* dev) {
    if (!cfg.gpu_timing || device != nullptr || dev == nullptr) {
      return;
    }
    device = dev;
    device->AddRef();
    D3D11_QUERY_DESC qd{};
    for (auto& s : gpu_slots) {
      qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
      dev->CreateQuery(&qd, &s.disjoint);
      qd.Query = D3D11_QUERY_TIMESTAMP;
      dev->CreateQuery(&qd, &s.begin);
      dev->CreateQuery(&qd, &s.end);
    }
  }

  void worker_loop(std::string jsonl_path) {
    std::ofstream ofs(jsonl_path, std::ios::binary | std::ios::trunc);
    for (;;) {
      std::deque<std::string> lines;
      std::deque<DumpJob> dumps;
      {
        std::unique_lock lk(mu);
        cv.wait(lk, [&] { return stop_worker || !line_queue.empty() || !dump_queue.empty(); });
        lines.swap(line_queue);
        dumps.swap(dump_queue);
        if (stop_worker && lines.empty() && dumps.empty()) {
          break;
        }
      }
      if (ofs.is_open()) {
        for (const auto& line : lines) {
          ofs << line << '\n';
        }
        ofs.flush();
      }
      for (const auto& d : dumps) {
        const std::string png_path =
            output_dir + "\\soulsframe_frame_" + std::to_string(d.frame) + ".png";
        if (write_uncompressed_rgb_png(png_path, d.width, d.height, d.rgb)) {
          SF_LOG("LabModule: dumped frame %llu -> %s", static_cast<unsigned long long>(d.frame),
                 png_path.c_str());
        } else {
          SF_LOG_WARN("LabModule: failed to write PNG dump for frame %llu",
                      static_cast<unsigned long long>(d.frame));
        }
      }
    }
  }
};

LabModule::LabModule(std::string output_dir) : impl_(std::make_unique<Impl>()) {
  impl_->output_dir = std::move(output_dir);
}

LabModule::~LabModule() = default;

bool LabModule::init(const sf::GameProfile&, const sf::Config& cfg) {
  impl_->cfg = cfg.lab;
  impl_->frame_dump_done = false;
  impl_->frames_written = 0;

  LARGE_INTEGER fq{};
  QueryPerformanceFrequency(&fq);
  impl_->qpc_freq = (fq.QuadPart > 0) ? static_cast<uint64_t>(fq.QuadPart) : 1'000'000ULL;
  LARGE_INTEGER now{};
  QueryPerformanceCounter(&now);
  impl_->start_qpc = static_cast<uint64_t>(now.QuadPart);

  impl_->stop_worker = false;
  const std::string jsonl_path = impl_->output_dir + "\\" + impl_->cfg.output_file;
  impl_->worker = std::thread(&Impl::worker_loop, impl_.get(), jsonl_path);
  impl_->active = true;

  SF_LOG("LabModule active (output=%s, capture_frames=%u, gpu_timing=%s, dump_frame=%u)",
         jsonl_path.c_str(), impl_->cfg.capture_frames, impl_->cfg.gpu_timing ? "true" : "false",
         impl_->cfg.dump_frame);
  return true;
}

void LabModule::on_present(sf::PresentCtx& ctx) {
  if (!impl_->active) {
    return;
  }
  if (impl_->cfg.capture_frames > 0U && impl_->frames_written >= impl_->cfg.capture_frames &&
      (impl_->cfg.dump_frame == 0U || impl_->frame_dump_done)) {
    return;
  }

  LARGE_INTEGER qpc_enter{};
  QueryPerformanceCounter(&qpc_enter);

  sf::lab::FrameRecord rec{};
  rec.frame = ctx.frame_index;
  const uint64_t elapsed_ticks =
      (static_cast<uint64_t>(qpc_enter.QuadPart) >= impl_->start_qpc)
          ? (static_cast<uint64_t>(qpc_enter.QuadPart) - impl_->start_qpc)
          : 0ULL;
  rec.t_present_ns = (elapsed_ticks * 1'000'000'000ULL) / impl_->qpc_freq;
  rec.frame_ms = ctx.delta_ms;
  rec.cpu_submit_ms = ctx.delta_ms;

  auto* sc = static_cast<IDXGISwapChain*>(ctx.swap_chain);
  if (sc != nullptr) {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* d3d_ctx = nullptr;
    if (SUCCEEDED(sc->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&dev))) &&
        dev != nullptr) {
      dev->GetImmediateContext(&d3d_ctx);

      if (ctx.frame_index == 1U || (ctx.frame_index % 30U) == 0U) {
        IDXGIDevice* dxgi_dev = nullptr;
        if (SUCCEEDED(
                dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgi_dev))) &&
            dxgi_dev != nullptr) {
          IDXGIAdapter* adapter = nullptr;
          if (SUCCEEDED(dxgi_dev->GetAdapter(&adapter)) && adapter != nullptr) {
            IDXGIAdapter3* adapter3 = nullptr;
            if (SUCCEEDED(adapter->QueryInterface(__uuidof(IDXGIAdapter3),
                                                  reinterpret_cast<void**>(&adapter3))) &&
                adapter3 != nullptr) {
              DXGI_QUERY_VIDEO_MEMORY_INFO vmi{};
              if (SUCCEEDED(
                      adapter3->QueryVideoMemoryInfo(0U, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vmi))) {
                impl_->last_vram_used_mb =
                    static_cast<double>(vmi.CurrentUsage) / (1024.0 * 1024.0);
                impl_->last_vram_budget_mb = static_cast<double>(vmi.Budget) / (1024.0 * 1024.0);
              }
              adapter3->Release();
            }
            adapter->Release();
          }
          dxgi_dev->Release();
        }
      }

      if (impl_->cfg.gpu_timing && d3d_ctx != nullptr) {
        impl_->ensure_gpu(dev);
        const size_t read_idx = (impl_->slot_cursor + 1U) % impl_->gpu_slots.size();
        auto& rslot = impl_->gpu_slots[read_idx];
        if (rslot.in_flight && rslot.disjoint != nullptr && rslot.begin != nullptr &&
            rslot.end != nullptr) {
          D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
          uint64_t t0 = 0ULL;
          uint64_t t1 = 0ULL;
          if (d3d_ctx->GetData(rslot.disjoint, &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) ==
                  S_OK &&
              d3d_ctx->GetData(rslot.begin, &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) ==
                  S_OK &&
              d3d_ctx->GetData(rslot.end, &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) ==
                  S_OK) {
            if (!dj.Disjoint && dj.Frequency > 0ULL && t1 >= t0) {
              rec.gpu_ms =
                  (static_cast<double>(t1 - t0) * 1000.0) / static_cast<double>(dj.Frequency);
            }
            rslot.in_flight = false;
          }
        }

        auto& wslot = impl_->gpu_slots[impl_->slot_cursor];
        if (!wslot.in_flight && wslot.disjoint != nullptr && wslot.begin != nullptr &&
            wslot.end != nullptr) {
          d3d_ctx->End(wslot.end);
          d3d_ctx->End(wslot.disjoint);
          wslot.in_flight = true;
        }
        impl_->slot_cursor = (impl_->slot_cursor + 1U) % impl_->gpu_slots.size();
        auto& next_slot = impl_->gpu_slots[impl_->slot_cursor];
        if (!next_slot.in_flight && next_slot.disjoint != nullptr && next_slot.begin != nullptr) {
          d3d_ctx->Begin(next_slot.disjoint);
          d3d_ctx->End(next_slot.begin);
        }
      }

      if (impl_->cfg.dump_frame > 0U && !impl_->frame_dump_done &&
          ctx.frame_index == impl_->cfg.dump_frame && d3d_ctx != nullptr) {
        ID3D11Texture2D* back = nullptr;
        if (SUCCEEDED(
                sc->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) &&
            back != nullptr) {
          D3D11_TEXTURE2D_DESC bd{};
          back->GetDesc(&bd);
          if (bd.SampleDesc.Count == 1U && bd.Width > 0U && bd.Height > 0U) {
            D3D11_TEXTURE2D_DESC sd = bd;
            sd.Usage = D3D11_USAGE_STAGING;
            sd.BindFlags = 0U;
            sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            sd.MiscFlags = 0U;
            ID3D11Texture2D* staging = nullptr;
            if (SUCCEEDED(dev->CreateTexture2D(&sd, nullptr, &staging)) && staging != nullptr) {
              d3d_ctx->CopyResource(staging, back);
              D3D11_MAPPED_SUBRESOURCE mapped{};
              if (SUCCEEDED(d3d_ctx->Map(staging, 0U, D3D11_MAP_READ, 0U, &mapped)) &&
                  mapped.pData != nullptr) {
                const bool is_bgra = (bd.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
                                      bd.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                                      bd.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS);
                DumpJob job{};
                job.frame = ctx.frame_index;
                job.width = bd.Width;
                job.height = bd.Height;
                job.rgb.resize(static_cast<size_t>(bd.Width) * bd.Height * 3U);
                const auto* base = static_cast<const uint8_t*>(mapped.pData);
                for (uint32_t y = 0U; y < bd.Height; ++y) {
                  const uint8_t* row = base + (static_cast<size_t>(y) * mapped.RowPitch);
                  for (uint32_t x = 0U; x < bd.Width; ++x) {
                    const size_t dst = ((static_cast<size_t>(y) * bd.Width) + x) * 3U;
                    const size_t src = static_cast<size_t>(x) * 4U;
                    job.rgb[dst] = is_bgra ? row[src + 2U] : row[src];
                    job.rgb[dst + 1U] = row[src + 1U];
                    job.rgb[dst + 2U] = is_bgra ? row[src] : row[src + 2U];
                  }
                }
                d3d_ctx->Unmap(staging, 0U);
                {
                  std::lock_guard lk(impl_->mu);
                  impl_->dump_queue.push_back(std::move(job));
                }
                impl_->frame_dump_done = true;
                rec.events.emplace_back("frame_dump");
              }
              staging->Release();
            }
          }
          back->Release();
        }
      }

      if (d3d_ctx != nullptr) {
        d3d_ctx->Release();
      }
      dev->Release();
    }
  }

  rec.vram_used_mb = impl_->last_vram_used_mb;
  rec.vram_budget_mb = impl_->last_vram_budget_mb;

  LARGE_INTEGER qpc_exit{};
  QueryPerformanceCounter(&qpc_exit);
  const uint64_t mod_ticks =
      (static_cast<uint64_t>(qpc_exit.QuadPart) >= static_cast<uint64_t>(qpc_enter.QuadPart))
          ? (static_cast<uint64_t>(qpc_exit.QuadPart) - static_cast<uint64_t>(qpc_enter.QuadPart))
          : 0ULL;
  rec.mod_overhead_ms =
      (static_cast<double>(mod_ticks) * 1000.0) / static_cast<double>(impl_->qpc_freq);

  if (impl_->cfg.capture_frames == 0U || impl_->frames_written < impl_->cfg.capture_frames) {
    std::string line = sf::lab::serialize_frame_record_jsonl(rec);
    {
      std::lock_guard lk(impl_->mu);
      impl_->line_queue.push_back(std::move(line));
    }
    ++impl_->frames_written;
  }
  impl_->cv.notify_one();
}

void LabModule::on_resize() {
  if (!impl_->active) {
    return;
  }
  impl_->release_gpu();
}

void LabModule::shutdown() {
  if (!impl_->active) {
    return;
  }
  impl_->active = false;
  {
    std::lock_guard lk(impl_->mu);
    impl_->stop_worker = true;
  }
  impl_->cv.notify_all();
  if (impl_->worker.joinable()) {
    impl_->worker.join();
  }
  impl_->release_gpu();
  SF_LOG("LabModule shutdown (frames_written=%llu)",
         static_cast<unsigned long long>(impl_->frames_written));
}

} // namespace sf::gfx
