#include "theme/qt_color_scheme.h"

#include "config/atomic_file.h"
#include "core/log.h"
#include "icons/freedesktop_key_file.h"
#include "theme/qt_environment.h"

#include <filesystem>
#include <glib.h>
#include <optional>
#include <vector>

namespace pollen::desktop::theme {
  namespace {
    namespace fs = std::filesystem;
    constexpr Logger kLog("qt-color-scheme");

    std::vector<fs::path> schemeDirs() {
      std::vector<fs::path> dirs{fs::path(g_get_user_data_dir()) / "color-schemes"};
      for (const auto* dir = g_get_system_data_dirs(); *dir; ++dir) {
        dirs.push_back(fs::path(*dir) / "color-schemes");
      }
      return dirs;
    }

    bool validId(const std::string& id) {
      return !id.empty()
          && id.find_first_of("/\\\r\n") == std::string::npos
          && g_utf8_validate(id.data(), static_cast<gssize>(id.size()), nullptr);
    }

    std::optional<freedesktop::KeyFile> readScheme(const fs::path& path) {
      if (!g_file_test(path.c_str(), G_FILE_TEST_IS_REGULAR)) {
        return {};
      }
      auto parsed = freedesktop::parseKeyFile(path);
      if (!parsed
          || (!parsed->file.value("Colors:Window", "BackgroundNormal")
              && !parsed->file.value("Colors:View", "BackgroundNormal"))) {
        return {};
      }
      return std::move(parsed->file);
    }

    std::string label(const freedesktop::KeyFile& scheme, const std::string& id) {
      for (const auto* locale = g_get_language_names(); *locale; ++locale) {
        auto name = scheme.value("General", std::string("Name[") + *locale + "]");
        if (name && !name->empty()) {
          return freedesktop::unescapeValue(*name);
        }
      }
      auto name = scheme.value("General", "Name");
      return name && !name->empty() ? freedesktop::unescapeValue(*name) : id;
    }

    // Qt reads individual palette groups. KDE's scheme manager also needs the file stem in UiSettings.
    std::string defaults(const freedesktop::KeyFile& scheme, const std::string& id) {
      std::string result = "[General]\nColorScheme=" + id + "\n\n[UiSettings]\nColorScheme=" + id + "\n";
      for (const auto& group : scheme.sectionNames()) {
        if (group.starts_with("Colors:") || group.starts_with("ColorEffects:") || group == "WM") {
          result += "\n[" + group + "]\n";
          for (const auto& [key, value] : *scheme.section(group)) {
            result.append(key).append("=").append(value).append("\n");
          }
        }
      }
      if (auto contrast = scheme.value("KDE", "contrast")) {
        result += "\n[KDE]\ncontrast=";
        result += *contrast;
        result += '\n';
      }
      return result;
    }
  } // namespace

  ipc::qt::Catalog QtColorScheme::catalog() const {
    ipc::qt::Catalog result{.overridden = qtPlatformOverridden(), .failed = m_failed};
    for (const auto& root : schemeDirs()) {
      g_autoptr(GDir) dir = g_dir_open(root.c_str(), 0, nullptr);
      if (!dir) {
        continue;
      }
      while (const char* entry = g_dir_read_name(dir)) {
        const fs::path path = root / entry;
        if (path.extension() != ".colors") {
          continue;
        }
        const auto id = path.stem().string();
        if (validId(id) && !result.schemes.contains(id)) {
          if (auto scheme = readScheme(path)) {
            result.schemes.emplace(id, label(*scheme, id));
          }
        }
      }
    }
    return result;
  }

  void QtColorScheme::apply(const std::string& id) {
    const auto path = qtDefaultsPath();
    m_failed = false;
    if (path.empty()) {
      m_failed = !id.empty();
      return;
    }
    std::string contents;
    if (validId(id)) {
      for (const auto& dir : schemeDirs()) {
        if (auto scheme = readScheme(dir / (id + ".colors"))) {
          contents = defaults(*scheme, id);
          break;
        }
      }
    }
    // Both config reloads and template completions reach here. Only publish actual changes.
    if (m_published == contents) {
      return;
    }
    if (contents.empty()) {
      std::error_code ec;
      fs::remove(path, ec);
      if (ec) {
        m_failed = true;
        kLog.warn("Could not remove {}: {}", path.string(), ec.message());
        return;
      }
    } else if (!writeTextFileAtomic(path, contents)) {
      m_failed = true;
      kLog.warn("Could not write {}", path.string());
      return;
    }
    m_published = std::move(contents);
  }

} // namespace pollen::desktop::theme
