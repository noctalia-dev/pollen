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

    std::optional<std::string> bindingError(const Binding& binding, const StringList& names) {
      for (const auto& command : {std::string_view(binding.action), std::string_view(binding.release)}) {
        if (auto target = scratchpadTarget(command); target && !std::ranges::contains(names, *target)) {
          return i18n::tr("settings.scratchpads.invalid-binding", "keys", shortcutLabel(binding.trigger));
        }
      }
      return {};
    }

    bool referenced(std::string_view name, const std::vector<Binding>& bindings, const std::vector<Record>& rules) {
      return std::ranges::any_of(
                 bindings,
                 [&](const Binding& b) {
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
    const auto names = scratchpadTargets(page == "scratchpads");
    const auto previous = scratchpadTargets(page != "scratchpads");
    if (names.size() == 1) {
      target = names.front();
    }
    BindingStore restored;
    if (page == "shortcuts") {
      restored = bindings;
      restored.reset();
    }
    const auto& rules = collections.at("rules");
    const auto& entries = page == "rules" ? rules.inherited : rules.entries;
    StringList missing;
    for (const auto& name : previous) {
      if (std::ranges::contains(names, name)) {
        continue;
      }
      if (referenced(name, page == "shortcuts" ? restored.items() : bindings.items(), entries)) {
        if (!std::ranges::contains(names, target)) {
          return false;
        }
        missing.push_back(name);
      }
    }
    if (page == "shortcuts") {
      bindings = std::move(restored);
    } else {
      collections.at(std::string(page)).reset();
    }
    for (const auto& name : missing) {
      retargetScratchpad(name, target);
    }
    return true;
  }

  std::optional<std::string> Model::scratchpadBindingError(const Binding& binding) const {
    return bindingError(binding, scratchpadTargets());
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
    return referenced(name, bindings.items(), collections.at("rules").entries);
  }

  void Model::retargetScratchpad(std::string_view from, std::string_view to) {
    bindings.retargetScratchpad(from, to);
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

  bool Model::restoreShortcut(std::size_t index, std::string_view target) {
    if (index >= bindings.items().size()) {
      return false;
    }
    if (bindings.isDefault(index)) {
      bindings.remove(index);
      return true;
    }
    const auto* base = bindings.defaultFor(index);
    const auto names = scratchpadTargets();
    if (base && bindingError(base->binding, names)) {
      if (names.size() == 1) {
        target = names.front();
      } else if (!std::ranges::contains(names, target)) {
        return false;
      }
      auto restored = base->binding;
      for (auto* command : {&restored.action, &restored.release}) {
        if (auto name = scratchpadTarget(*command); name && !std::ranges::contains(names, *name)) {
          *command = scratchpadCommand(*command, target);
        }
      }
      return bindings.save(std::move(restored), index);
    }
    bindings.remove(index);
    return true;
  }

  SettingsRegistry::SaveResult
  SettingsRegistry::validateScratchpads(const BindingStore& bindings, const Collections& collections) {
    const auto names = targets(collections);
    for (const auto& binding : bindings.items()) {
      if (auto error = bindingError(binding, names)) {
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
