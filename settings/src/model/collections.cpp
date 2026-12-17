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
    if (entries[index].defaults && labelKey == "window_rule[].match.app_id") {
      return i18n::tr("settings.collections.all-windows");
    }
    return i18n::tr(itemKey) + " " + std::to_string(index + 1);
  }

  StringList Collection::names() const {
    StringList result;
    for (const auto& entry : entries) {
      if (auto it = entry.fields.find(labelKey); it != entry.fields.end()) {
        result.push_back(std::get<std::string>(it->second));
      }
    }
    return result;
  }

  void Collection::add() {
    selected = entries.size();
    entries.emplace_back();
  }

  bool Collection::remove() {
    if (entries.empty() || !entries[selected].changed()) {
      return false;
    }
    if (fixedMatch()) {
      entries[selected].restore();
      return true;
    }
    entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(selected));
    if (selected && selected == entries.size()) {
      --selected;
    }
    return true;
  }

  bool Collection::canMove(int offset) const {
    const auto next = static_cast<std::ptrdiff_t>(selected) + offset;
    if (next < 0 || static_cast<std::size_t>(next) >= entries.size()) {
      return false;
    }
    return !entries.empty() && entries[selected].changed() && entries[static_cast<std::size_t>(next)].changed();
  }

  bool Collection::move(int offset) {
    if (!canMove(offset)) {
      return false;
    }
    const auto target = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(selected) + offset);
    std::swap(entries[selected], entries[target]);
    selected = target;
    return true;
  }
} // namespace pollen
