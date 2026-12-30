#include "theme/template_inputs.h"

#include "config/config_service.h"
#include "config/interface_settings.h"
#include "core/log.h"
#include "pollen-desktop-ipc/fonts.h"
#include "umbriel-ipc/client.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <nlohmann/json.hpp>
#include <utility>

namespace pollen::desktop::theme {
  namespace {
    constexpr Logger kLog("template_inputs");

    bool cursorPath(std::string_view name) { return name == "cursor" || name.starts_with("cursor."); }
  } // namespace

  TemplateInputs TemplateInputs::capture(const ConfigService& config) {
    const auto families = config.fontFamilies();
    const double points = config.config().shell.font.size;
    return {
        .config = config.configTable(),
        .appearance =
            toml::table{
                {"font",
                 toml::table{
                     {ipc::fonts::family, families.regular},
                     {ipc::fonts::monospace, families.monospace},
                     {ipc::fonts::size, std::lround(text::pixelsFromPoints(points))},
                     {"size_pt", points}
                 }},
                {"gtk", toml::table{{"theme", config::systemGtkTheme()}}},
            },
        .iconTheme = config.iconTheme(),
    };
  }

  void TemplateInputs::resolveCursor() {
    namespace compositor = pollen::umbriel::ipc;
    const auto socket = compositor::socketPath();
    std::string theme;
    int size = 24;
    if (!socket.empty()) {
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
      const auto cursor = compositor::configGet(socket, "input.cursor", deadline);
      if (cursor && cursor->is_object()) {
        if (const auto name = cursor->find("theme"); name != cursor->end() && name->is_string()) {
          theme = name->get<std::string>();
        }
        if (const auto pixels = cursor->find("size");
            pixels != cursor->end() && pixels->is_number_integer() && *pixels > 0 && *pixels <= 512) {
          size = pixels->get<int>();
        }
      } else {
        kLog.debug("Cursor settings unavailable: {}", cursor ? "missing input.cursor" : cursor.error());
      }
    }
    if (theme.empty()) {
      const char* inherited = std::getenv("XCURSOR_THEME");
      theme = inherited && *inherited ? inherited : "default";
    }
    appearance.insert_or_assign("cursor", toml::table{{"theme", theme}, {"size", size}});
  }

  bool TemplateInputs::writeContext(const std::filesystem::path& path, const std::set<std::string>& refresh) const {
    auto context = appearance;
    if (!refresh.empty()) {
      toml::array selected;
      for (const auto& entry : refresh) {
        selected.push_back(entry);
      }
      context.insert("refresh", std::move(selected));
    }
    std::ofstream out(path);
    out << context;
    out.close();
    if (!out) {
      kLog.warn("Cannot write template context {}", path.string());
    }
    return out.good();
  }

  bool TemplateInputs::changed(std::string_view path, const TemplateInputs& previous) const {
    if (path == "icon_theme") {
      return iconTheme != previous.iconTheme;
    }
    if (path == "config" || path.starts_with("config.")) {
      if (config == previous.config) {
        return false;
      }
      if (!config || !previous.config) {
        return true;
      }
      if (path == "config") {
        return *config != *previous.config;
      }
      path.remove_prefix(7);
      return config->at_path(path) != previous.config->at_path(path);
    }
    return appearance.at_path(path) != previous.appearance.at_path(path);
  }

  TemplateHistory::Selection TemplateHistory::affected(const TemplateInputs& next) const {
    Selection selected;
    for (const auto& [source, entries] : m_reads) {
      for (const auto& [entry, paths] : entries) {
        if (std::ranges::any_of(paths, [&](const auto& path) { return next.changed(path, previous); })) {
          selected[source].insert(entry);
        }
      }
    }
    return selected;
  }

  void TemplateHistory::record(const std::string& source, std::string_view report) {
    try {
      auto reads = nlohmann::json::parse(report).get<Reads>();
      auto& entries = m_reads[source];
      for (auto& [entry, paths] : reads) {
        entries.insert_or_assign(entry, std::move(paths));
      }
    } catch (const nlohmann::json::exception& error) {
      kLog.warn("Invalid template usage report from '{}': {}", source, error.what());
    }
  }

  bool TemplateHistory::usesCursor() const {
    return std::ranges::any_of(m_reads, [](const auto& source) {
      return std::ranges::any_of(source.second, [](const auto& entry) {
        return std::ranges::any_of(entry.second, cursorPath);
      });
    });
  }
} // namespace pollen::desktop::theme
