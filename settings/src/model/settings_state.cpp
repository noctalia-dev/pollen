#include "model/settings_state.h"

#include "catalog/value_codec.h"

#include <algorithm>
#include <stdexcept>

namespace pollen {
  namespace {
    std::optional<Value> resolved(
        const Setting& field, const std::optional<ConfigValue>& inherited, const std::optional<ConfigValue>& local
    ) {
      auto base = inherited ? displayValue(field, *inherited) : std::optional(field.initial);
      if (!base) {
        return base;
      }
      if (local) {
        return displayValue(field, *local);
      }
      // The variable table overlays each edited name separately, even when both layers agree (environmentOverrides).
      return field.id == kEnvironment ? std::optional(field.initial) : base;
    }
  } // namespace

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
      std::string_view id, std::optional<ConfigValue> inherited, std::optional<ConfigValue> overrideValue
  ) {
    auto it = m_entries.find(id);
    if (it == m_entries.end() || it->second.state.pending()) {
      return false;
    }
    auto& [field, state] = it->second;
    auto display = resolved(field, inherited, overrideValue);
    if (!display) {
      return false;
    }
    state = {
        .inherited = std::move(inherited),
        .savedOverride = overrideValue,
        .overrideValue = std::move(overrideValue),
        .displayed = std::move(*display),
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
    // Umbriel includes its defaults in the inherited layer. The desktop drops redundant overrides itself.
    if (inherits(field, value)
        || (field.storage == Storage::Compositor
            && field.id != kEnvironment
            && state.inherited
            && displayValue(field, *state.inherited) == value)) {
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
    state.displayed = resolved(field, state.inherited, value).value();
  }

  bool SettingsState::reset(std::string_view id) {
    auto it = m_entries.find(id);
    if (it == m_entries.end() || !it->second.state.supported) {
      return false;
    }
    it->second.restore({});
    return true;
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

  SettingsState::Edits SettingsState::overrides() const {
    Edits result;
    for (const auto& [id, entry] : m_entries) {
      result.emplace_hint(result.end(), id, entry.state.overrideValue);
    }
    return result;
  }

  void SettingsState::restore(const Edits& overrides) {
    for (const auto& [id, value] : overrides) {
      m_entries.at(id).restore(value);
    }
  }

  void SettingsState::discard(Storage storage) {
    for (auto& [id, entry] : m_entries) {
      if (entry.field.storage == storage && entry.state.pending()) {
        entry.restore(entry.state.savedOverride);
      }
    }
  }
} // namespace pollen
