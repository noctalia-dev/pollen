#pragma once

#include "pollen-desktop-ipc/gtk.h"

#include <optional>
#include <string>

class ConfigService;

namespace pollen::desktop::theme {
  class GtkThemeSync {
  public:
    explicit GtkThemeSync(ConfigService& config) : m_config(config) {}

    void apply();
    ipc::gtk::Catalog catalog() const;

  private:
    ConfigService& m_config;
    std::optional<std::string> m_choice;
    bool m_failed = false;
  };
} // namespace pollen::desktop::theme
