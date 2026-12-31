#pragma once

#include "catalog/catalog.h"

#include <utility>

namespace pollen::fields {
  // The owner of a setting declares its default and limits. A desktop setting reads them from the desktop's schema
  // (backends/desktop/schema.h), so its builders take none.
  struct DesktopOwned {
    constexpr operator Owner() const { return Owner::Shell; }
  };
  struct CompositorOwned {
    constexpr operator Owner() const { return Owner::Compositor; }
  };
  namespace O {
    inline constexpr DesktopOwned Shell;
    inline constexpr CompositorOwned Compositor;
  } // namespace O
  inline const StringList outputChoices{"Automatic"};

  inline StringList enumChoices(const auto& options) {
    StringList choices;
    choices.reserve(std::size(options));
    for (const auto& option : options) {
      choices.emplace_back(option.key);
    }
    return choices;
  }

  // Controls show hundredths as whole numbers; the config stores the fraction.
  inline bool percentUnit(std::string_view unit) { return unit == "%" || unit.starts_with(" × 0.01"); }

  inline Setting toggle(
      std::string id, std::string page, std::string group, CompositorOwned owner, bool initial,
      std::string keywords = {}
  ) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::Toggle, initial};
    s.keywords = std::move(keywords);
    return s;
  }
  inline Setting choice(
      std::string id, std::string page, std::string group, CompositorOwned owner, StringList choices, int initial = 0,
      std::string keywords = {}
  ) {
    Setting s{std::move(id), std::move(page), std::move(group),
              owner,         Control::Choice, choices.at(static_cast<std::size_t>(initial))};
    s.choices = std::move(choices);
    s.keywords = std::move(keywords);
    return s;
  }
  inline Setting segmented(
      std::string id, std::string page, std::string group, CompositorOwned owner, StringList choices, int initial = 0,
      std::string keywords = {}
  ) {
    auto s = choice(
        std::move(id), std::move(page), std::move(group), owner, std::move(choices), initial, std::move(keywords)
    );
    s.control = Control::Segmented;
    return s;
  }
  inline Setting appDefault(std::string id, std::string group, Association target, std::string keywords) {
    Setting s{std::move(id), "apps", std::move(group), Owner::Service, Control::Application, std::string{}};
    s.storage = Storage::AppDefault;
    s.association = std::move(target);
    s.keywords = std::move(keywords);
    return s;
  }
  inline Setting range(
      std::string id, std::string page, std::string group, CompositorOwned owner, int initial, int min, int max,
      int step, std::string unit = {}
  ) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::Range, initial};
    s.minimum = min;
    s.maximum = max;
    s.step = step;
    s.umbriel.scale = percentUnit(unit) ? 100 : 0;
    s.unit = std::move(unit);
    return s;
  }
  inline Setting stepper(
      std::string id, std::string page, std::string group, CompositorOwned owner, int initial, int min, int max,
      int step, std::string unit = {}
  ) {
    auto s = range(std::move(id), std::move(page), std::move(group), owner, initial, min, max, step, std::move(unit));
    s.control = Control::Stepper;
    return s;
  }
  inline Setting optionalStepper(
      std::string id, std::string page, std::string group, CompositorOwned owner, int min, int max,
      std::string unit = {}
  ) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::OptionalStepper, std::optional<int>{}};
    s.minimum = min;
    s.maximum = max;
    s.umbriel.scale = percentUnit(unit) ? 100 : 0;
    s.unit = std::move(unit);
    return s;
  }
  inline Setting
  entry(std::string id, std::string page, std::string group, CompositorOwned owner, std::string initial) {
    return {std::move(id), std::move(page), std::move(group), owner, Control::Text, std::move(initial)};
  }
  inline Setting
  colorPicker(std::string id, std::string page, std::string group, CompositorOwned owner, std::string initial) {
    return {std::move(id), std::move(page), std::move(group), owner, Control::Color, std::move(initial)};
  }
  inline Setting list(
      std::string id, std::string page, std::string group, CompositorOwned owner, StringList initial,
      std::string keywords = {}
  ) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::List, std::move(initial)};
    s.keywords = std::move(keywords);
    return s;
  }

  inline std::vector<Setting> inStorage(Storage where, std::vector<Setting> list) {
    for (auto& s : list) {
      s.storage = where;
    }
    return list;
  }

  inline Setting
  toggle(std::string id, std::string page, std::string group, DesktopOwned owner, std::string keywords = {}) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::Toggle, false};
    s.keywords = std::move(keywords);
    return s;
  }
  inline Setting choice(
      std::string id, std::string page, std::string group, DesktopOwned owner, StringList choices,
      std::string keywords = {}
  ) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::Choice, choices.front()};
    s.choices = std::move(choices);
    s.keywords = std::move(keywords);
    return s;
  }
  inline Setting segmented(
      std::string id, std::string page, std::string group, DesktopOwned owner, StringList choices,
      std::string keywords = {}
  ) {
    auto s = choice(std::move(id), std::move(page), std::move(group), owner, std::move(choices), std::move(keywords));
    s.control = Control::Segmented;
    return s;
  }
  inline Setting
  range(std::string id, std::string page, std::string group, DesktopOwned owner, int step, std::string unit = {}) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::Range, 0};
    s.step = step;
    s.unit = std::move(unit);
    return s;
  }
  inline Setting
  stepper(std::string id, std::string page, std::string group, DesktopOwned owner, int step, std::string unit = {}) {
    auto s = range(std::move(id), std::move(page), std::move(group), owner, step, std::move(unit));
    s.control = Control::Stepper;
    return s;
  }
  inline Setting length(std::string id, std::string page, std::string group, DesktopOwned owner) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::Length, std::string("0px")};
    return s;
  }
  inline Setting
  optionalStepper(std::string id, std::string page, std::string group, DesktopOwned owner, std::string unit = {}) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::OptionalStepper, std::optional<int>{}};
    s.unit = std::move(unit);
    return s;
  }
  inline Setting entry(std::string id, std::string page, std::string group, DesktopOwned owner) {
    return {std::move(id), std::move(page), std::move(group), owner, Control::Text, std::string{}};
  }
  inline Setting colorPicker(std::string id, std::string page, std::string group, DesktopOwned owner) {
    return {std::move(id), std::move(page), std::move(group), owner, Control::Color, std::string{}};
  }
  inline Setting
  list(std::string id, std::string page, std::string group, DesktopOwned owner, std::string keywords = {}) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::List, StringList{}};
    s.keywords = std::move(keywords);
    return s;
  }

  // A page can group fields from different config tables under the same heading.
  // Each method returns the added setting so the caller can chain declarations on it.
  template <class OwnedBy> struct SectionBase {
    std::vector<Setting>& out;
    OwnedBy owner;
    std::string page, group, prefix;
    Storage storage = Storage::Local; // Local keeps the owner-derived default.
    bool ruleCondition = false;
    std::vector<Condition> visibleWhen;

    Setting& add(Setting s) const {
      if (storage != Storage::Local) {
        s.storage = storage;
      }
      s.ruleCondition = ruleCondition;
      s.visibleWhen = visibleWhen;
      return out.emplace_back(std::move(s));
    }
  };

  struct Section : SectionBase<CompositorOwned> {
    Setting& flag(const std::string& key, bool value = false) const {
      return add(toggle(prefix + key, page, group, owner, value));
    }

    Setting& select(const std::string& key, StringList choices, int index = 0) const {
      return add(choice(prefix + key, page, group, owner, std::move(choices), index));
    }

    Setting& segments(const std::string& key, StringList choices, int index = 0) const {
      return add(segmented(prefix + key, page, group, owner, std::move(choices), index));
    }

    Setting& text(const std::string& key, std::string initial = {}) const {
      return add(entry(prefix + key, page, group, owner, std::move(initial)));
    }

    Setting& number(const std::string& key, int value, int lo, int hi, std::string unit = {}) const {
      return add(stepper(prefix + key, page, group, owner, value, lo, hi, 1, std::move(unit)));
    }

    Setting& optional(const std::string& key, int lo, int hi, std::string unit = {}) const {
      return add(optionalStepper(prefix + key, page, group, owner, lo, hi, std::move(unit)));
    }

    Setting& slider(const std::string& key, int value, int lo, int hi, int step, std::string unit) const {
      return add(range(prefix + key, page, group, owner, value, lo, hi, step, std::move(unit)));
    }

    Setting& percent(const std::string& key, int value, int lo = 0, int hi = 100) const {
      return add(range(prefix + key, page, group, owner, value, lo, hi, 1, "%"));
    }

    Setting& items(const std::string& key, StringList values, StringList options = {}) const {
      auto field = list(prefix + key, page, group, owner, std::move(values));
      field.choices = std::move(options);
      return add(std::move(field));
    }

    Setting& checks(const std::string& key, StringList values, StringList options) const {
      auto& field = items(key, std::move(values), std::move(options));
      field.control = Control::MultiSelect;
      return field;
    }
  };

  struct DesktopSection : SectionBase<DesktopOwned> {
    Setting& flag(const std::string& key) const { return add(toggle(prefix + key, page, group, owner)); }
    Setting& select(const std::string& key, StringList choices) const {
      return add(choice(prefix + key, page, group, owner, std::move(choices)));
    }
    Setting& segments(const std::string& key, StringList choices) const {
      return add(segmented(prefix + key, page, group, owner, std::move(choices)));
    }
    Setting& text(const std::string& key) const { return add(entry(prefix + key, page, group, owner)); }
    Setting& number(const std::string& key, std::string unit = {}) const {
      return add(stepper(prefix + key, page, group, owner, 1, std::move(unit)));
    }
    Setting& slider(const std::string& key, int step, std::string unit) const {
      return add(range(prefix + key, page, group, owner, step, std::move(unit)));
    }
    Setting& percent(const std::string& key) const { return add(range(prefix + key, page, group, owner, 1, "%")); }
    Setting& items(const std::string& key, StringList options = {}) const {
      auto field = list(prefix + key, page, group, owner);
      field.choices = std::move(options);
      return add(std::move(field));
    }
    Setting& checks(const std::string& key, StringList options) const {
      auto& field = items(key, std::move(options));
      field.control = Control::MultiSelect;
      return field;
    }
  };
} // namespace pollen::fields
