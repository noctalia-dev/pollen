#include "model/settings_state.h"

#include "catalog/value_codec.h"
#include "i18n/i18n.h"

#include <algorithm>
#include <stdexcept>

namespace pollen {

  SettingsState::SettingsState() {
    for (const auto& field : settings()) {
      if (!field.scalar()) {
        continue;
      }
      if (!m_entries.try_emplace(field.id, Entry{field, {.displayed = field.initial}}).second) {
        throw std::logic_error("Duplicate registered setting: " + field.id);
      }
    }
  }

  const SettingsState::State* SettingsState::find(std::string_view id) const {
    auto it = m_entries.find(id);
    return it == m_entries.end() ? nullptr : &it->second.state;
  }

  bool SettingsState::load(
      std::string_view id, std::optional<ConfigValue> inherited, std::optional<ConfigValue> overrideValue,
      bool resetOnMatch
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
        .resetOnMatch = resetOnMatch,
    };
    return true;
  }

  void SettingsState::markUnsupported(const std::string& id) {
    auto& entry = m_entries.at(id);
    entry.state = {.displayed = entry.field.initial, .supported = false};
  }

  bool SettingsState::set(std::string_view id, const Value& value) {
    auto it = m_entries.find(id);
    if (it == m_entries.end() || !it->second.state.supported) {
      return false;
    }
    auto& [field, state] = it->second;
    if (inherits(field, value)
        || (state.resetOnMatch && state.inherited && displayValue(field, *state.inherited) == value)) {
      return reset(id);
    }
    // Returning a rounded control to its saved position preserves the exact wire value.
    if (state.savedOverride && displayValue(field, *state.savedOverride) == value) {
      state.overrideValue = state.savedOverride;
      state.displayed = value;
      return true;
    }
    auto next = configValue(field, value);
    if (!next) {
      return false;
    }
    state.overrideValue = std::move(next);
    state.displayed = value;
    return true;
  }

  void SettingsState::Entry::restore(const std::optional<ConfigValue>& value) {
    state.overrideValue = value;
    // Both layers were validated on load. A reset always follows the inherited layer.
    const auto& effective = value ? value : state.inherited;
    state.displayed = effective ? displayValue(field, *effective).value() : field.initial;
  }

  bool SettingsState::reset(std::string_view id) {
    auto it = m_entries.find(id);
    if (it == m_entries.end() || !it->second.state.supported) {
      return false;
    }
    it->second.restore({});
    return true;
  }

  SettingsState::SaveResult
  SettingsState::validate(const KeybindStore& keybinds, const Collections& collections) const {
    // Check related fields together before asking Umbriel to apply the batch.
    const auto& size = std::get<std::optional<int>>(find("appearance.title_bar.button_size")->displayed);
    if (size && *size > std::get<int>(find("appearance.title_bar.height")->displayed)) {
      return std::unexpected(i18n::tr("settings.validation.title-bar"));
    }
    if (find("animation.workspaces.style")->displayed == Value{"Reveal"}
        && std::get<std::string>(find("animation.workspaces.effect")->displayed).empty()) {
      return std::unexpected(i18n::tr("settings.validation.workspace-effect"));
    }
    return validateScratchpads(keybinds, collections);
  }

  bool SettingsState::pending(Storage storage) const {
    return std::ranges::any_of(m_entries, [storage](const auto& item) {
      return item.second.field.storage == storage && item.second.state.pending();
    });
  }

  SettingsState::SaveResult SettingsState::save(Storage storage, const Writer& write, bool additionalEdits) {
    Edits edits;
    for (const auto& [id, entry] : m_entries) {
      if (entry.field.storage == storage && entry.state.pending()) {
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

  void SettingsState::discard(Storage storage) {
    for (auto& [id, entry] : m_entries) {
      if (entry.field.storage == storage && entry.state.pending()) {
        entry.restore(entry.state.savedOverride);
      }
    }
  }
} // namespace pollen
