#pragma once

#include "catalog/catalog.h"

#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace pollen {
  struct Collection;
  using Collections = std::map<std::string, Collection, std::less<>>;

  class SettingsState {
  public:
    struct State {
      std::optional<ConfigValue> inherited;
      std::optional<ConfigValue> savedOverride;
      std::optional<ConfigValue> overrideValue;
      Value displayed;
      bool supported = true;
      bool resetOnMatch = true;

      bool pending() const { return overrideValue != savedOverride; }
    };

    // Missing keys stay untouched. An entry with no value removes a saved override.
    using Edits = std::map<std::string, std::optional<ConfigValue>, std::less<>>;
    using SaveResult = std::expected<void, std::string>;
    using Writer = std::function<SaveResult(const Edits&)>;

    SettingsState();
    const State* find(std::string_view id) const;
    bool load(
        std::string_view id, std::optional<ConfigValue> inherited, std::optional<ConfigValue> overrideValue,
        bool resetOnMatch = true
    );
    void markUnsupported(const std::string& id);
    bool set(std::string_view id, const Value& value);
    bool reset(std::string_view id);
    bool pending(Storage storage) const;
    [[nodiscard]] SaveResult save(Storage storage, const Writer& write, bool additionalEdits = false);
    [[nodiscard]] static SaveResult validateScratchpads(const KeybindStore& keybinds, const Collections& collections);
    void discard(Storage storage);
    // Every field's current override, to give back to restore() later.
    Edits overrides() const;
    void restore(const Edits& overrides);

  private:
    struct Entry {
      const Setting& field;
      State state;

      void restore(const std::optional<ConfigValue>& value);
    };
    std::map<std::string, Entry, std::less<>> m_entries;
  };
} // namespace pollen
