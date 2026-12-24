#pragma once

#include "pollen-desktop-ipc/gtk.h"

#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>

class ConfigService;

namespace pollen::desktop::theme {
  class GtkThemeSync {
  public:
    explicit GtkThemeSync(ConfigService& config) : m_config(config) {}

    void apply();
    bool applyPointer(const nlohmann::json& overrides, ipc::gtk::PointerChanges changes) const;
    ipc::gtk::Catalog catalog() const;

  private:
    ConfigService& m_config;
    std::optional<std::string> m_choice, m_icons;
    bool m_failed = false;
  };
} // namespace pollen::desktop::theme
