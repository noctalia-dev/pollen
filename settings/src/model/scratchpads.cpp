#include "i18n/i18n.h"
#include "model/model.h"
#include "util/string_utils.h"

#include <algorithm>

namespace pollen {
  namespace {
    constexpr auto ruleTarget = "window_rule[].default_scratchpad";

    StringList targets(const Collections& collections, bool inherited = false) {
      auto names = collections.at("scratchpads").names(inherited);
      if (names.empty()) {
        names.emplace_back("default");
      }
      return names;
    }

    std::optional<std::string> keybindError(const Keybind& keybind, const StringList& names) {
      for (const auto& command : {std::string_view(keybind.action), std::string_view(keybind.release)}) {
        if (auto target = scratchpadTarget(command); target && !std::ranges::contains(names, *target)) {
          return i18n::tr("settings.scratchpads.invalid-keybind", "keys", keybindLabel(keybind.trigger));
        }
      }
      return {};
    }

    bool referenced(std::string_view name, const std::vector<Keybind>& keybinds, const std::vector<Record>& rules) {
      return std::ranges::any_of(
                 keybinds,
                 [&](const Keybind& b) {
                   return scratchpadTarget(b.action) == name || scratchpadTarget(b.release) == name;
                 }
             )
          || std::ranges::any_of(rules, [&](const Record& rule) {
               return rule.fields.contains(ruleTarget) && std::get<std::string>(rule.fields.at(ruleTarget)) == name;
             });
    }

  } // namespace

  StringList Model::scratchpadTargets(bool inherited) const { return targets(collections, inherited); }

  bool Model::resetWithScratchpads(std::string_view page, std::string_view target) {
    // Resetting one layer can leave references to pads that only exist in the other (checkScratchpads).
    const auto kind = collectionKind(page);
    const bool pads = kind == CollectionKind::Scratchpads;
    const bool keybindsPage = pollen::page(page).view == PageView::Keybinds;
    const auto names = scratchpadTargets(pads);
    const auto previous = scratchpadTargets(!pads);
    if (names.size() == 1) {
      target = names.front();
    }
    KeybindStore restored;
    if (keybindsPage) {
      restored = keybinds;
      restored.reset();
    }
    const auto& rules = collections.at("rules");
    const auto& entries = kind == CollectionKind::WindowRules ? rules.inherited : rules.entries;
    StringList missing;
    for (const auto& name : previous) {
      if (std::ranges::contains(names, name)) {
        continue;
      }
      if (referenced(name, keybindsPage ? restored.items() : keybinds.items(), entries)) {
        if (!std::ranges::contains(names, target)) {
          return false;
        }
        missing.push_back(name);
      }
    }
    if (keybindsPage) {
      keybinds = std::move(restored);
    } else {
      collections.at(std::string(page)).reset();
    }
    for (const auto& name : missing) {
      retargetScratchpad(name, target);
    }
    return true;
  }

  std::optional<std::string> Model::scratchpadKeybindError(const Keybind& keybind) const {
    return keybindError(keybind, scratchpadTargets());
  }

  std::optional<std::string> Model::scratchpadNameError(std::string_view name) const {
    if (StringUtils::isBlank(name) || name == "default" || name.starts_with("--")) {
      return i18n::tr("settings.scratchpads.invalid-name");
    }
    const auto& group = collections.at("scratchpads");
    for (std::size_t i = 0; i < group.entries.size(); ++i) {
      const auto& fields = group.entries[i].fields;
      if (i != group.selected
          && fields.contains(group.labelKey)
          && std::get<std::string>(fields.at(group.labelKey)) == name) {
        return i18n::tr("settings.scratchpads.duplicate", "name", name);
      }
    }
    return {};
  }

  bool Model::scratchpadReferenced(std::string_view name) const {
    return referenced(name, keybinds.items(), collections.at("rules").entries);
  }

  void Model::retargetScratchpad(std::string_view from, std::string_view to) {
    keybinds.retargetScratchpad(from, to);
    for (auto& rule : collections.at("rules").entries) {
      auto field = rule.fields.find(ruleTarget);
      if (field != rule.fields.end() && std::get<std::string>(field->second) == from) {
        field->second = std::string(to);
      }
    }
  }

  bool Model::removeScratchpad(std::string_view replacement) {
    auto& pads = collections.at("scratchpads");
    if (pads.entries.empty()) {
      return false;
    }
    const auto& fields = pads.entries.at(pads.selected).fields;
    if (auto it = fields.find(pads.labelKey); it != fields.end()) {
      const auto& name = std::get<std::string>(it->second);
      if (scratchpadReferenced(name)) {
        const auto names = pads.names();
        if (names.size() == 1) {
          replacement = "default";
        } else if (name == replacement || !std::ranges::contains(names, replacement)) {
          return false;
        }
        retargetScratchpad(name, replacement);
      }
    }
    return pads.remove();
  }

  bool Model::restoreKeybind(std::size_t index, std::string_view target) {
    if (index >= keybinds.items().size()) {
      return false;
    }
    if (keybinds.isDefault(index)) {
      keybinds.remove(index);
      return true;
    }
    const auto* base = keybinds.defaultFor(index);
    const auto names = scratchpadTargets();
    if (base && keybindError(base->keybind, names)) {
      if (names.size() == 1) {
        target = names.front();
      } else if (!std::ranges::contains(names, target)) {
        return false;
      }
      auto restored = base->keybind;
      for (auto* command : {&restored.action, &restored.release}) {
        if (auto name = scratchpadTarget(*command); name && !std::ranges::contains(names, *name)) {
          *command = scratchpadCommand(*command, target);
        }
      }
      return keybinds.save(std::move(restored), index);
    }
    keybinds.remove(index);
    return true;
  }

  SettingsRegistry::SaveResult
  SettingsRegistry::validateScratchpads(const KeybindStore& keybinds, const Collections& collections) {
    const auto names = targets(collections);
    for (const auto& keybind : keybinds.items()) {
      if (auto error = keybindError(keybind, names)) {
        return std::unexpected(*error);
      }
    }
    for (const auto& rule : collections.at("rules").entries) {
      auto target = rule.fields.find(ruleTarget);
      if (target != rule.fields.end() && !std::ranges::contains(names, std::get<std::string>(target->second))) {
        return std::unexpected(
            i18n::tr("settings.scratchpads.invalid-rule", "name", std::get<std::string>(target->second))
        );
      }
    }
    return {};
  }
} // namespace pollen
