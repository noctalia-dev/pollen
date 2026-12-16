#pragma once

#include "catalog.h"

#include <utility>

namespace pollen::fields {
  using O = Owner;
  inline Setting toggle(
      std::string id, std::string page, std::string group, std::string title, std::string desc, O owner, bool initial,
      std::string keywords = {}
  ) {
    return {
        std::move(id),
        std::move(page),
        std::move(group),
        std::move(title),
        std::move(desc),
        std::move(keywords),
        owner,
        Control::Toggle,
        initial,
        {},
        0,
        100,
        1,
        {}
    };
  }
  inline Setting choice(
      std::string id, std::string page, std::string group, std::string title, std::string desc, O owner,
      std::vector<std::string> choices, int initial = 0, std::string keywords = {}
  ) {
    return {
        std::move(id),
        std::move(page),
        std::move(group),
        std::move(title),
        std::move(desc),
        std::move(keywords),
        owner,
        Control::Choice,
        choices.at(static_cast<std::size_t>(initial)),
        std::move(choices),
        0,
        100,
        1,
        {}
    };
  }
  inline Setting appDefault(
      std::string id, std::string group, std::string title, std::string desc, std::vector<std::string> candidates,
      std::string keywords = {}
  ) {
    return {
        std::move(id),
        "apps",
        std::move(group),
        std::move(title),
        std::move(desc),
        std::move(keywords),
        O::Service,
        Control::Application,
        candidates.front(),
        std::move(candidates),
        0,
        100,
        1,
        {}
    };
  }
  inline Setting range(
      std::string id, std::string page, std::string group, std::string title, std::string desc, O owner, int initial,
      int min, int max, int step, std::string unit = {}
  ) {
    Setting s{
        std::move(id),
        std::move(page),
        std::move(group),
        std::move(title),
        std::move(desc),
        {},
        owner,
        Control::Range,
        initial,
        {},
        0,
        100,
        1,
        {}
    };
    s.minimum = min;
    s.maximum = max;
    s.step = step;
    s.unit = std::move(unit);
    return s;
  }
  inline Setting stepper(
      std::string id, std::string page, std::string group, std::string title, std::string desc, O owner, int initial,
      int min, int max, int step, std::string unit = {}
  ) {
    auto s = range(
        std::move(id), std::move(page), std::move(group), std::move(title), std::move(desc), owner, initial, min, max,
        step, std::move(unit)
    );
    s.control = Control::Stepper;
    return s;
  }
  inline Setting length(
      std::string id, std::string page, std::string group, std::string title, std::string desc, O owner, int initial
  ) {
    return {
        std::move(id),
        std::move(page),
        std::move(group),
        std::move(title),
        std::move(desc),
        {},
        owner,
        Control::Length,
        std::to_string(initial) + "px",
        {},
        0,
        4096,
        1,
        {}
    };
  }
  inline Setting optionalStepper(
      std::string id, std::string page, std::string group, std::string title, std::string desc, O owner, int min,
      int max
  ) {
    return {
        std::move(id),
        std::move(page),
        std::move(group),
        std::move(title),
        std::move(desc),
        {},
        owner,
        Control::OptionalStepper,
        std::optional<int>{},
        {},
        min,
        max,
        1,
        {}
    };
  }
  inline Setting entry(
      std::string id, std::string page, std::string group, std::string title, std::string desc, O owner,
      std::string initial
  ) {
    return {
        std::move(id),
        std::move(page),
        std::move(group),
        std::move(title),
        std::move(desc),
        {},
        owner,
        Control::Text,
        std::move(initial),
        {},
        0,
        100,
        1,
        {}
    };
  }
  inline Setting colorPicker(
      std::string id, std::string page, std::string group, std::string title, std::string desc, O owner,
      std::string initial
  ) {
    auto s = entry(
        std::move(id), std::move(page), std::move(group), std::move(title), std::move(desc), owner, std::move(initial)
    );
    s.control = Control::Color;
    return s;
  }
  inline Setting list(
      std::string id, std::string page, std::string group, std::string title, std::string desc, O owner,
      StringList initial
  ) {
    return {
        std::move(id),
        std::move(page),
        std::move(group),
        std::move(title),
        std::move(desc),
        {},
        owner,
        Control::List,
        std::move(initial),
        {},
        0,
        100,
        1,
        {}
    };
  }

  // A page can group fields from different config tables under the same heading.
  struct Section {
    std::vector<Setting>& out;
    Owner owner;
    std::string page, title, prefix;
    void flag(std::string key, std::string label, std::string help, bool value = false) const {
      out.push_back(toggle(prefix + key, page, title, label, help, owner, value));
    }
    void select(std::string key, std::string label, std::string help, StringList choices, int index = 0) const {
      out.push_back(choice(prefix + key, page, title, label, help, owner, std::move(choices), index));
    }
    void text(std::string key, std::string label, std::string help, std::string initial = {}) const {
      out.push_back(entry(prefix + key, page, title, label, help, owner, initial));
    }
    void number(
        std::string key, std::string label, std::string help, int value, int lo, int hi, std::string unit = {}
    ) const {
      out.push_back(stepper(prefix + key, page, title, label, help, owner, value, lo, hi, 1, unit));
    }
    void optional(std::string key, std::string label, std::string help, int lo, int hi) const {
      out.push_back(optionalStepper(prefix + key, page, title, label, help, owner, lo, hi));
    }
    void percent(std::string key, std::string label, std::string help, int value, int lo = 0, int hi = 100) const {
      out.push_back(range(prefix + key, page, title, label, help, owner, value, lo, hi, 1, "%"));
    }
    void items(std::string key, std::string label, std::string help, StringList values, StringList options = {}) const {
      auto field = list(prefix + key, page, title, label, help, owner, std::move(values));
      field.choices = std::move(options);
      out.push_back(std::move(field));
    }
  };
} // namespace pollen::fields
