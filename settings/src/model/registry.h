#pragma once

#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace pollen {
  struct Setting;
  struct Collection;
  class KeybindStore;
  using Collections = std::map<std::string, Collection, std::less<>>;
  enum class Owner { Shell, Compositor, Files, Greeter, Portal, Service };
  using StringList = std::vector<std::string>;
  using Value = std::variant<bool, int, std::string, StringList, std::optional<int>>;
  using Values = std::map<std::string, Value, std::less<>>;

  // Controls use integer percentages and presentation names. Keep the original
  // config values so displaying a rounded number never changes an override.
  using NumberList = std::vector<double>;
  using ConfigValue = std::variant<bool, int, double, std::string, StringList, NumberList>;

  class SettingsRegistry {
  public:
    struct State {
      std::optional<ConfigValue> inherited;
      std::optional<ConfigValue> savedOverride;
      std::optional<ConfigValue> overrideValue;
      Value displayed;
      bool supported = true;

      bool pending() const { return overrideValue != savedOverride; }
    };

    // Missing keys stay untouched. An entry with no value removes a saved override.
    using Edits = std::map<std::string, std::optional<ConfigValue>, std::less<>>;
    using SaveResult = std::expected<void, std::string>;
    using Writer = std::function<SaveResult(const Edits&)>;

    SettingsRegistry();
    const State* find(std::string_view id) const;
    bool load(std::string_view id, std::optional<ConfigValue> inherited, std::optional<ConfigValue> overrideValue);
    void markUnsupported(const std::string& id);
    bool set(std::string_view id, const Value& value);
    bool reset(std::string_view id);
    [[nodiscard]] SaveResult save(Owner owner, const Writer& write, bool additionalEdits = false);
    [[nodiscard]] SaveResult validate(const KeybindStore& keybinds, const Collections& collections) const;
    void discard(Owner owner);

  private:
    [[nodiscard]] static SaveResult validateScratchpads(const KeybindStore& keybinds, const Collections& collections);

    struct Entry {
      const Setting& field;
      State state;

      void restore(const std::optional<ConfigValue>& value);
    };

    std::map<std::string, Entry, std::less<>> m_entries;
  };
} // namespace pollen
