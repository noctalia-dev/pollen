#include "registry.h"

#include "catalog.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace pollen {
  namespace {
    std::optional<Value> displayValue(const Setting& field, const Scalar& value) {
      const auto& spec = *field.binding;
      if (std::holds_alternative<Boolean>(spec)) {
        if (const auto* flag = std::get_if<bool>(&value)) {
          return *flag;
        }
      } else if (const auto* range = std::get_if<IntegerRange>(&spec)) {
        if (const auto* n = std::get_if<int>(&value); n && *n >= range->minimum && *n <= range->maximum) {
          return *n;
        }
      } else if (std::holds_alternative<Percentage>(spec)) {
        if (const auto* n = std::get_if<double>(&value);
            n && *n >= field.minimum / 100.0 && *n <= field.maximum / 100.0) {
          return static_cast<int>(std::lround(*n * 100));
        }
      } else if (const auto* token = std::get_if<std::string>(&value)) {
        const auto& tokens = std::get<EnumValues>(spec).tokens;
        const auto it = std::ranges::find(tokens, *token);
        if (it != tokens.end()) {
          return field.choices.at(static_cast<std::size_t>(it - tokens.begin()));
        }
      }
      return {};
    }

    std::optional<Scalar> configValue(const Setting& field, const Value& value) {
      if (value.index() != field.initial.index()) {
        return {};
      }
      if (const auto* flag = std::get_if<bool>(&value)) {
        return *flag;
      }
      if (const auto* n = std::get_if<int>(&value)) {
        if (*n < field.minimum || *n > field.maximum) {
          return {};
        }
        if (std::holds_alternative<Percentage>(*field.binding)) {
          return *n / 100.0;
        }
        return *n;
      }
      if (const auto* choice = std::get_if<std::string>(&value)) {
        const auto it = std::ranges::find(field.choices, *choice);
        if (it != field.choices.end()) {
          return std::get<EnumValues>(*field.binding).tokens.at(static_cast<std::size_t>(it - field.choices.begin()));
        }
      }
      return {};
    }
  } // namespace

  SettingsRegistry::SettingsRegistry() {
    for (const auto& field : settings()) {
      if (!field.binding) {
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

  bool
  SettingsRegistry::load(std::string_view id, std::optional<Scalar> inherited, std::optional<Scalar> overrideValue) {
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

  bool SettingsRegistry::set(std::string_view id, const Value& value) {
    auto it = m_entries.find(id);
    if (it == m_entries.end()) {
      return false;
    }
    auto& [field, state] = it->second;
    auto next = configValue(field, value);
    if (!next) {
      return false;
    }
    state.overrideValue = std::move(next);
    state.displayed = value;
    return true;
  }

  void SettingsRegistry::Entry::restore(const std::optional<Scalar>& value) {
    state.overrideValue = value;
    // Both layers were validated on load. A reset always follows the inherited layer.
    const auto& effective = value ? value : state.inherited;
    state.displayed = effective ? displayValue(field, *effective).value() : field.initial;
  }

  bool SettingsRegistry::reset(std::string_view id) {
    auto it = m_entries.find(id);
    if (it == m_entries.end()) {
      return false;
    }
    it->second.restore({});
    return true;
  }

  SettingsRegistry::SaveResult SettingsRegistry::save(Owner owner, const Writer& write) {
    Edits edits;
    for (const auto& [id, entry] : m_entries) {
      if (entry.field.owner == owner && entry.state.pending()) {
        edits.emplace(id, entry.state.overrideValue);
      }
    }
    if (edits.empty()) {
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
