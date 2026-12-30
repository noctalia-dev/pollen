#pragma once

#include "pollen-desktop-ipc/gtk.h"

#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <string_view>

class ConfigService;

namespace pollen::desktop::theme {
  class GtkThemeSync {
  public:
    explicit GtkThemeSync(ConfigService& config) : m_config(config) {}

    void apply();
    void applyColorScheme(std::string_view mode) const;
    bool applyPointer(const nlohmann::json& overrides, ipc::gtk::PointerChanges changes) const;
    ipc::gtk::Catalog catalog() const;

  private:
    struct FontChoice {
      std::string family;
      float size = 0;
      bool operator==(const FontChoice&) const = default;
    };
    ConfigService& m_config;
    std::optional<std::string> m_choice, m_icons;
    std::optional<FontChoice> m_interfaceFont, m_monospaceFont;
    bool m_failed = false;
  };
} // namespace pollen::desktop::theme
