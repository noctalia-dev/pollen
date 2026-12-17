#include "i18n/i18n.h"
#include "model/model.h"

#include <algorithm>

namespace pollen {
  const Collections& defaultCollections() {
    static const Collections defaults{
        {"rules", {"settings.collections.rule", "window_rule[].match.app_id", {}}},
        {"layers", {"settings.collections.layer", "layer_rule[].match.namespace", {}}},
        {"workspace-rules", {"settings.collections.workspace", "workspace[].name", {}}},
        {"scratchpads", {"settings.collections.scratchpad", "scratchpad[].name", {}}},
        {"devices", {"settings.collections.device", "input.device[].name", {}}},
    };
    return defaults;
  }

  std::string Collection::label(std::size_t index) const {
    const auto& fields = entries.at(index).fields;
    auto value = fields.find(labelKey);
    if (value == fields.end() && labelKey == "window_rule[].match.app_id") {
      value = fields.find("window_rule[].match.title");
    }
    if (value != fields.end()) {
      return std::get<std::string>(value->second);
    }
    if (const auto& details = entries[index].inherited; details && !details->empty()) {
      return details->front().first + " = " + details->front().second;
    }
    return i18n::tr(itemKey) + " " + std::to_string(index + 1);
  }

  void Collection::add() {
    selected = entries.size();
    entries.emplace_back();
  }

  bool Collection::remove() {
    if (!editable()) {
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
    if (!editable() || entries[target].inherited) {
      return false;
    }
    std::swap(entries[selected], entries[target]);
    selected = target;
    return true;
  }
} // namespace pollen
