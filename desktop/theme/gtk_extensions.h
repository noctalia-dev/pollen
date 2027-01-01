#pragma once

#include "config/toml.h" // IWYU pragma: keep

#include <algorithm>
#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::desktop::theme {
  // A community entry with `gtk_extension = "gtk3"` (or "gtk4") ships CSS for one GTK app. It renders to
  // pollen-extensions/ next to gtk.css, and the built-in GTK template imports pollen-extensions.css,
  // which lists the enabled ones.
  inline constexpr std::string_view kGtkExtension = "gtk_extension";
  // The built-in template that themes every toolkit in kGtkToolkits.
  inline constexpr std::string_view kGtkTemplate = "gtk";
  inline constexpr std::array<std::string_view, 2> kGtkToolkits{"gtk3", "gtk4"};

  inline bool isGtkToolkit(std::string_view id) { return std::ranges::contains(kGtkToolkits, id); }
  // Unexpanded, for display and rendering. `gtk` must satisfy isGtkToolkit.
  std::string gtkExtensionPath(std::string_view gtk, std::string_view app, std::string_view entry);
  // Files the enabled entries of a validated community manifest render for `gtk`.
  std::vector<std::filesystem::path> gtkExtensionFiles(const toml::table& manifest, std::string_view gtk);
  // Import exactly the `files` that exist and delete other extensions of `gtk`.
  bool syncGtkExtensions(std::string_view gtk, const std::vector<std::filesystem::path>& files);
} // namespace pollen::desktop::theme
