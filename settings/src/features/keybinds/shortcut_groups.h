#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace pollen {
  class Model;
  struct Setting;

  struct ShortcutGroup {
    std::string id;
    std::string title;
    // Keep the original indices in KeybindStore. Only the view is sorted.
    std::vector<std::size_t> indices;
    std::map<std::size_t, std::size_t> overlaps;
  };

  std::vector<ShortcutGroup> shortcutGroups(const Model& model, std::string_view query);
  std::vector<const Setting*> desktopShortcuts(const Model& model, std::string_view query);
} // namespace pollen
