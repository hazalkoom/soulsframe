#pragma once

#include "core/config.h"
#include "core/module.h"

#include <memory>
#include <string>

namespace sf::gfx {

/// Release-safe Capture Schema v1 JSONL telemetry and optional PNG frame-dump module
/// (`[modules] lab_capture`, `[lab]`, PLAN-v3 §6.2).
///
/// Writes JSONL and PNG artifacts exclusively on a background worker thread so the render
/// thread never blocks on disk I/O.
class LabModule final : public sf::Module {
public:
  explicit LabModule(std::string output_dir);
  ~LabModule() override;

  const char* name() const override { return "lab_capture"; }
  bool is_enabled(const sf::Config& cfg) const override { return cfg.modules.lab_capture; }
  bool init(const sf::GameProfile& profile, const sf::Config& cfg) override;
  void on_present(sf::PresentCtx& ctx) override;
  void on_resize() override;
  void shutdown() override;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace sf::gfx
