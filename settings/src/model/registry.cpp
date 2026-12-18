#include "model/registry.h"

#include "catalog/catalog.h"
#include "i18n/i18n.h"
#include "backends/umbriel/values.h"

#include <algorithm>
#include <stdexcept>

namespace pollen {
  using namespace umbriel;

  SettingsRegistry::SettingsRegistry() {
    for (const auto& field : settings()) {
      if (!field.globalOverride()) {
        continue;
      }
      if (!m_entries.try_emplace(field.id, Entry{field, {.displayed = field.initial}}).second) {
        throw std::logic_error("Duplicate registered setting: " + field.id);
      }
    }
  }

  const SettingsRegistry::State* SettingsRegistry::find(std::string_view id) const {
    auto it = m_entries.find(id);
    return it == m_entries.end() ? nullptr : &it->second.state;
  }

  bool SettingsRegistry::load(
      std::string_view id, std::optional<ConfigValue> inherited, std::optional<ConfigValue> overrideValue
  ) {
    auto it = m_entries.find(id);
    if (it == m_entries.end() || it->second.state.pending()) {
      return false;
    }
    auto& [field, state] = it->second;
    auto display = inherited ? displayValue(field, *inherited) : std::optional(field.initial);
    if (!display) {
      return false;
    }
    if (overrideValue) {
      display = displayValue(field, *overrideValue);
      if (!display) {
        return false;
      }
    }
    state = {
        .inherited = std::move(inherited),
        .savedOverride = overrideValue,
        .overrideValue = std::move(overrideValue),
        .displayed = std::move(*display),
    };
    return true;
  }

  void SettingsRegistry::markUnsupported(const std::string& id) {
    auto& entry = m_entries.at(id);
    entry.state = {.displayed = entry.field.initial, .supported = false};
  }

  bool SettingsRegistry::set(std::string_view id, const Value& value) {
    auto it = m_entries.find(id);
    if (it == m_entries.end() || !it->second.state.supported) {
      return false;
    }
    auto& [field, state] = it->second;
    if (inherits(field, value) || (state.inherited && displayValue(field, *state.inherited) == value)) {
      return reset(id);
    }
    auto next = configValue(field, value);
    if (!next) {
      return false;
    }
    state.overrideValue = std::move(next);
    state.displayed = value;
    return true;
  }

  void SettingsRegistry::Entry::restore(const std::optional<ConfigValue>& value) {
    state.overrideValue = value;
    // Both layers were validated on load. A reset always follows the inherited layer.
    const auto& effective = value ? value : state.inherited;
    state.displayed = effective ? displayValue(field, *effective).value() : field.initial;
  }

  bool SettingsRegistry::reset(std::string_view id) {
    auto it = m_entries.find(id);
    if (it == m_entries.end() || !it->second.state.supported) {
      return false;
    }
    it->second.restore({});
    return true;
  }

  SettingsRegistry::SaveResult
  SettingsRegistry::validate(const BindingStore& bindings, const Collections& collections) const {
    // Check related fields together before asking Umbriel to apply the batch.
    const auto& size = std::get<std::optional<int>>(find("appearance.title_bar.button_size")->displayed);
    if (size && *size > std::get<int>(find("appearance.title_bar.height")->displayed)) {
      return std::unexpected(i18n::tr("settings.validation.title-bar"));
    }
    if (find("animation.workspaces.style")->displayed == Value{"Reveal"}
        && std::get<std::string>(find("animation.workspaces.effect")->displayed).empty()) {
      return std::unexpected(i18n::tr("settings.validation.workspace-effect"));
    }
    return validateScratchpads(bindings, collections);
  }

  SettingsRegistry::SaveResult SettingsRegistry::save(Owner owner, const Writer& write, bool additionalEdits) {
    Edits edits;
    for (const auto& [id, entry] : m_entries) {
      if (entry.field.owner == owner && entry.state.pending()) {
        edits.emplace(id, entry.state.overrideValue);
      }
    }
    if (edits.empty() && !additionalEdits) {
      return {};
    }
    auto result = write(edits);
    if (result) {
      for (auto& [id, value] : edits) {
        m_entries.at(id).state.savedOverride = std::move(value);
      }
    }
    return result;
  }

  void SettingsRegistry::discard(Owner owner) {
    for (auto& [id, entry] : m_entries) {
      if (entry.field.owner == owner && entry.state.pending()) {
        entry.restore(entry.state.savedOverride);
      }
    }
  }
} // namespace pollen
