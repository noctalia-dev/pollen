#pragma once

#include "catalog/catalog.h"

#include <utility>

namespace pollen::fields {
  using O = Owner;
  inline const StringList outputChoices{"Automatic"};

  inline Setting
  toggle(std::string id, std::string page, std::string group, O owner, bool initial, std::string keywords = {}) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::Toggle, initial};
    s.keywords = std::move(keywords);
    return s;
  }

  inline Setting choice(
      std::string id, std::string page, std::string group, O owner, StringList choices, int initial = 0,
      std::string keywords = {}
  ) {
    Setting s{std::move(id), std::move(page), std::move(group),
              owner,         Control::Choice, choices.at(static_cast<std::size_t>(initial))};
    s.choices = std::move(choices);
    s.keywords = std::move(keywords);
    return s;
  }

  inline Setting segmented(
      std::string id, std::string page, std::string group, O owner, StringList choices, int initial = 0,
      std::string keywords = {}
  ) {
    auto s = choice(
        std::move(id), std::move(page), std::move(group), owner, std::move(choices), initial, std::move(keywords)
    );
    s.control = Control::Segmented;
    return s;
  }

  inline Setting appDefault(std::string id, std::string group, StringList candidates, std::string keywords = {}) {
    auto s = choice(std::move(id), "apps", std::move(group), O::Service, std::move(candidates), 0, std::move(keywords));
    s.control = Control::Application;
    return s;
  }

  inline Setting range(
      std::string id, std::string page, std::string group, O owner, int initial, int min, int max, int step,
      std::string unit = {}
  ) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::Range, initial};
    s.minimum = min;
    s.maximum = max;
    s.step = step;
    s.unit = std::move(unit);
    return s;
  }

  inline Setting stepper(
      std::string id, std::string page, std::string group, O owner, int initial, int min, int max, int step,
      std::string unit = {}
  ) {
    auto s = range(std::move(id), std::move(page), std::move(group), owner, initial, min, max, step, std::move(unit));
    s.control = Control::Stepper;
    return s;
  }

  inline Setting length(std::string id, std::string page, std::string group, O owner, int initial) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::Length, std::to_string(initial) + "px"};
    s.maximum = 4096;
    return s;
  }

  inline Setting optionalStepper(
      std::string id, std::string page, std::string group, O owner, int min, int max, std::string unit = {}
  ) {
    Setting s{std::move(id), std::move(page), std::move(group), owner, Control::OptionalStepper, std::optional<int>{}};
    s.minimum = min;
    s.maximum = max;
    s.unit = std::move(unit);
    return s;
  }

  inline Setting entry(std::string id, std::string page, std::string group, O owner, std::string initial) {
    return {std::move(id), std::move(page), std::move(group), owner, Control::Text, std::move(initial)};
  }

  inline Setting colorPicker(std::string id, std::string page, std::string group, O owner, std::string initial) {
    return {std::move(id), std::move(page), std::move(group), owner, Control::Color, std::move(initial)};
  }

  inline Setting list(std::string id, std::string page, std::string group, O owner, StringList initial) {
    return {std::move(id), std::move(page), std::move(group), owner, Control::List, std::move(initial)};
  }

  // A page can group fields from different config tables under the same heading.
  struct Section {
    std::vector<Setting>& out;
    Owner owner;
    std::string page, group, prefix;

    void flag(const std::string& key, bool value = false) const {
      out.push_back(toggle(prefix + key, page, group, owner, value));
    }

    void select(const std::string& key, StringList choices, int index = 0) const {
      out.push_back(choice(prefix + key, page, group, owner, std::move(choices), index));
    }

    void segments(const std::string& key, StringList choices, int index = 0) const {
      out.push_back(segmented(prefix + key, page, group, owner, std::move(choices), index));
    }

    void text(const std::string& key, std::string initial = {}) const {
      out.push_back(entry(prefix + key, page, group, owner, std::move(initial)));
    }

    void number(const std::string& key, int value, int lo, int hi, std::string unit = {}) const {
      out.push_back(stepper(prefix + key, page, group, owner, value, lo, hi, 1, std::move(unit)));
    }

    void optional(const std::string& key, int lo, int hi) const {
      out.push_back(optionalStepper(prefix + key, page, group, owner, lo, hi));
    }

    void slider(const std::string& key, int value, int lo, int hi, int step, std::string unit) const {
      out.push_back(range(prefix + key, page, group, owner, value, lo, hi, step, std::move(unit)));
    }

    void percent(const std::string& key, int value, int lo = 0, int hi = 100) const {
      out.push_back(range(prefix + key, page, group, owner, value, lo, hi, 1, "%"));
    }

    void items(const std::string& key, StringList values, StringList options = {}) const {
      auto field = list(prefix + key, page, group, owner, std::move(values));
      field.choices = std::move(options);
      out.push_back(std::move(field));
    }

    void checks(const std::string& key, StringList values, StringList options) const {
      items(key, std::move(values), std::move(options));
      out.back().control = Control::MultiSelect;
    }
  };
} // namespace pollen::fields
