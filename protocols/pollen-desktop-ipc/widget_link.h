#pragma once

#include "plugin_id.h"

#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>

namespace pollen::desktop::ipc {
  // A single page argument survives both argv and org.freedesktop.Application handoff.
  struct WidgetLink {
    std::string bar, widget, monitor;
    static constexpr std::string_view prefix = "bars:";

    std::string page() const { return std::string(prefix) + nlohmann::json::array({bar, widget, monitor}).dump(); }

    static std::optional<WidgetLink> parse(std::string_view page) {
      if (!page.starts_with(prefix)) {
        return {};
      }
      auto parts = nlohmann::json::parse(page.substr(prefix.size()), nullptr, false);
      if (!parts.is_array()
          || parts.size() != 3
          || !parts[0].is_string()
          || !parts[1].is_string()
          || !parts[2].is_string()) {
        return {};
      }
      WidgetLink link{parts[0], parts[1], parts[2]};
      if (link.bar.empty() || link.widget.empty()) {
        return {};
      }
      return link;
    }
  };

  struct PluginLink {
    std::string id;
    static constexpr std::string_view prefix = "plugins:";

    std::string page() const { return std::string(prefix) + id; }

    static std::optional<PluginLink> parse(std::string_view page) {
      if (!page.starts_with(prefix) || !isValidPluginId(page.substr(prefix.size()))) {
        return {};
      }
      return PluginLink{std::string(page.substr(prefix.size()))};
    }
  };
} // namespace pollen::desktop::ipc
