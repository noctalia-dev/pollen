#include "catalog.h"
#include "i18n/i18n.h"

#include <algorithm>

namespace pollen {
  const Collections& defaultCollections() {
    static const Collections defaults{
        {"rules",
         {"settings.collections.rule",
          "window_rule[].match.app_id",
          {{{"window_rule[].match.title", std::string("Picture-in-Picture")},
            {"window_rule[].default_floating", std::string("Yes")},
            {"window_rule[].default_pinned", std::string("Yes")}},
           {{"window_rule[].match.app_id", std::string("org.gnome.Calculator")},
            {"window_rule[].default_floating", std::string("Yes")}},
           {{"window_rule[].match.app_id", std::string("dev.noctalia.Luciole")},
            {"window_rule[].default_workspace", std::string("Files")}}}}},
        {"layers",
         {"settings.collections.layer",
          "layer_rule[].match.namespace",
          {{{"layer_rule[].match.namespace", std::string("panel")}}}}},
        {"workspace-rules",
         {"settings.collections.workspace",
          "workspace[].name",
          {{{"workspace[].name", std::string("Code")}}, {{"workspace[].name", std::string("Media")}}}}},
        {"scratchpads",
         {"settings.collections.scratchpad", "scratchpad[].name", {{{"scratchpad[].name", std::string("Notes")}}}}},
        {"devices",
         {"settings.collections.device",
          "input.device[].name",
          {{{"input.device[].name", std::string("USB mouse")}},
           {{"input.device[].name", std::string("Built-in touchpad")}}}}},
    };
    return defaults;
  }

  std::string Collection::label(std::size_t index) const {
    const auto& fields = entries.at(index);
    auto value = fields.find(labelKey);
    if (value == fields.end() && labelKey == "window_rule[].match.app_id") {
      value = fields.find("window_rule[].match.title");
    }
    if (value != fields.end()) {
      return std::get<std::string>(value->second);
    }
    return i18n::tr(itemKey) + " " + std::to_string(index + 1);
  }

  void Collection::add() {
    selected = entries.size();
    entries.emplace_back();
  }

  bool Collection::remove() {
    if (entries.empty()) {
      return false;
    }
    entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(selected));
    if (selected && selected == entries.size()) {
      --selected;
    }
    return true;
  }

  bool Collection::move(int offset) {
    const auto next = static_cast<std::ptrdiff_t>(selected) + offset;
    if (next < 0 || static_cast<std::size_t>(next) >= entries.size()) {
      return false;
    }
    const auto target = static_cast<std::size_t>(next);
    std::swap(entries[selected], entries[target]);
    selected = target;
    return true;
  }
} // namespace pollen
