#pragma once

#include <filesystem>
#include <glib.h>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>

namespace pollen {
  // Generated variants can share a label. Prefer the selected ID, then the inherited one.
  // Break ties by directory ID so filesystem order never changes a choice (cursors_test, desktop_schema_test).
  inline void addThemeChoice(
      std::map<std::string, std::string>& choices, const std::string& label, const std::string& id,
      std::string_view selected, std::string_view system
  ) {
    auto [it, inserted] = choices.try_emplace(label, id);
    if (!inserted) {
      auto rank = [&](std::string_view candidate) {
        return std::tuple{candidate != selected, candidate != system, candidate != label, candidate};
      };
      if (rank(id) < rank(it->second)) {
        it->second = id;
      }
    }
  }

  // A missing index is valid for a cursor directory. Hidden themes stay out of pickers.
  inline std::optional<std::string> themeLabel(
      const std::filesystem::path& path, const char* group, const char* requiredKey = nullptr,
      bool indexOptional = false
  ) {
    const auto index = path / "index.theme";
    if (!g_file_test(index.c_str(), G_FILE_TEST_IS_REGULAR)) {
      return indexOptional ? std::optional(path.filename().string()) : std::nullopt;
    }
    auto* file = g_key_file_new();
    std::optional<std::string> label;
    if (g_key_file_load_from_file(file, index.c_str(), G_KEY_FILE_NONE, nullptr) && g_key_file_has_group(file, group)) {
      if (!g_key_file_get_boolean(file, group, "Hidden", nullptr)
          && (!requiredKey || g_key_file_has_key(file, group, requiredKey, nullptr))) {
        auto* name = g_key_file_get_locale_string(file, group, "Name", nullptr, nullptr);
        label = name && *name ? std::string(name) : path.filename().string();
        g_free(name);
      }
    } else if (indexOptional) {
      label = path.filename().string();
    }
    g_key_file_free(file);
    return label;
  }
} // namespace pollen
