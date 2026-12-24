#pragma once

#include <filesystem>
#include <glib.h>
#include <optional>
#include <string>

namespace pollen {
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
