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
  enum class Owner { Shell, Compositor, Files, Greeter, Portal, Service };
  using StringList = std::vector<std::string>;
  using Value = std::variant<bool, int, std::string, StringList, std::optional<int>>;
  using Values = std::map<std::string, Value, std::less<>>;

  // Controls use integer percentages and presentation names. Keep the original
  // config values so displaying a rounded number never changes an override.
  using Scalar = std::variant<bool, int, double, std::string>;
  struct IntegerRange {
    int minimum, maximum;
  };
  struct Percentage {};
  struct Boolean {};
  struct EnumValues {
    StringList tokens;
  };
  using ScalarSpec = std::variant<Boolean, IntegerRange, Percentage, EnumValues>;

  class SettingsRegistry {
  public:
    struct State {
      std::optional<Scalar> inherited;
      std::optional<Scalar> savedOverride;
      std::optional<Scalar> overrideValue;
      Value displayed;

      bool pending() const { return overrideValue != savedOverride; }
    };

    // Missing keys stay untouched. An entry with no value removes a saved override.
    using Edits = std::map<std::string, std::optional<Scalar>, std::less<>>;
    using SaveResult = std::expected<void, std::string>;
    using Writer = std::function<SaveResult(const Edits&)>;

    SettingsRegistry();
    const State* find(std::string_view id) const;
    bool load(std::string_view id, std::optional<Scalar> inherited, std::optional<Scalar> overrideValue);
    bool set(std::string_view id, const Value& value);
    bool reset(std::string_view id);
    [[nodiscard]] SaveResult save(Owner owner, const Writer& write);
    void discard(Owner owner);

  private:
    struct Entry {
      const Setting& field;
      State state;

      void restore(const std::optional<Scalar>& value);
    };
    std::map<std::string, Entry, std::less<>> m_entries;
  };
} // namespace pollen
