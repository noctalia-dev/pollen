#include "model/model.h"

#include "catalog/value_codec.h"

#include <algorithm>
#include <map>
#include <ranges>
#include <set>
#include <unordered_set>

namespace pollen {
  Model::Model(Profile profile) {
    m_bars.push_back(defaultSurface("default"));
    for (const auto& s : settings()) {
      if (s.storage == Storage::Local) {
        m_values.emplace(s.id, s.initial);
      }
    }
    m_initialProfile["profile.display_name"] = std::move(profile.displayName);
    m_initialProfile["profile.portrait"] = std::string(profile.picture.empty() ? "Initials" : "Photo");
    m_initialProfile["shell.avatar_path"] = std::move(profile.picture);
    resetPage("profile");
  }

  const Value& Model::get(const Setting& s) const {
    if (s.storage == Storage::Motion) {
      static const Value reduced = true, normal = false;
      return !std::get<bool>(get("shell.animation.enabled")) && !std::get<bool>(get("animation.enabled")) ? reduced
                                                                                                          : normal;
    }
    if (s.scalar()) {
      const auto& displayed = state.find(s.id)->displayed;
      if (s.id == "shell.avatar_path" && std::get<std::string>(displayed).empty()) {
        return m_initialProfile.at(s.id);
      }
      return displayed;
    }
    if (auto it = collections.find(s.page); it != collections.end()) {
      const auto& group = it->second;
      const bool draft = editingRule(s);
      if (!draft && group.entries.empty()) {
        return s.initial;
      }
      const auto& fields = draft ? ruleDraft->entry.fields : group.entries.at(group.selected).fields;
      auto value = fields.find(s.id);
      return value == fields.end() ? s.initial : value->second;
    }
    if (s.storage == Storage::Output) {
      return outputValue(s);
    }
    if (s.storage == Storage::DesktopWidget) {
      if (m_selectedDesktopWidget >= desktopWidgets.size()) {
        return s.initial;
      }
      const auto& values = desktopWidgets[m_selectedDesktopWidget].settings;
      auto it = values.find(s.id);
      return it == values.end() ? s.initial : it->second;
    }
    if (s.storage == Storage::Widget) {
      if (auto it = m_barWidgets.find(m_selectedWidget); it != m_barWidgets.end()) {
        const auto& values = it->second.values;
        if (auto value = values.find(s.id); value != values.end()) {
          return value->second;
        }
      }
      if (s.id == "widget.common.capsule" || s.id == "widget.common.show_tooltip") {
        return get("bar." + s.widgetKey);
      }
      return s.initial;
    }
    if (s.surface()) {
      const auto& profile = surfaceProfile();
      auto it = profile.overrides.find(m_barScope);
      if (it != profile.overrides.end()) {
        auto value = it->second.find(s.id);
        if (value != it->second.end()) {
          return value->second;
        }
        if (s.id.starts_with("bar.radius_") && it->second.contains("bar.radius")) {
          return it->second.at("bar.radius");
        }
      }
      return profile.base.at(s.id);
    }
    return m_values.at(s.id);
  }

  const Value& Model::get(std::string_view id) const { return get(setting(id)); }

  bool Model::matchesConditions(const std::vector<Condition>& conditions) const {
    return std::ranges::all_of(conditions, [this](const Condition& c) {
      const Value& current = get(c.key);
      switch (c.op) {
      case Condition::Op::True:
        return std::holds_alternative<bool>(current) && std::get<bool>(current);
      case Condition::Op::Equal:
        return current == c.value;
      case Condition::Op::NotEqual:
        return current != c.value;
      }
      return true;
    });
  }

  bool Model::isVisible(const Setting& s) const {
    if (editingRule(s)) {
      return true;
    }
    if ((s.id == "widget.dock.magnification_scale" || s.id == "widget.dock.icon_shadow")
        && std::get<std::string>(get("widget.dock.appearance")) == "auto") {
      const auto& docks = surfaceProfile().magnifiedDocks;
      const auto it = docks.find(m_barScope);
      return it != docks.end() && std::ranges::contains(it->second, m_selectedWidget);
    }
    return matchesConditions(s.visibleWhen) && (s.hiddenWhen.empty() || !matchesConditions(s.hiddenWhen));
  }

  bool Model::isEnabled(const Setting& s) const {
    if (editingRule(s)) {
      return true;
    }
    return matchesConditions(s.enabledWhen);
  }

  bool Model::hasDependents(std::string_view id) const {
    static const auto controllers = [] {
      std::unordered_set<std::string_view> keys;
      auto collect = [&](const std::vector<Setting>& list) {
        for (const auto& s : list) {
          for (const auto* conditions : {&s.visibleWhen, &s.hiddenWhen, &s.enabledWhen}) {
            for (const auto& c : *conditions) {
              keys.insert(c.key);
            }
          }
        }
      };
      collect(settings());
      collect(widgetSettings());
      // Scale and outline affect the usable thickness of an auto-styled Dock.
      keys.insert("widget.common.scale");
      keys.insert("widget.common.capsule_border");
      for (const auto& s : settings()) {
        if (!s.maxFrom.empty()) {
          keys.insert(s.maxFrom);
        }
        for (const auto& rule : s.choiceWhen) {
          keys.insert(rule.when.key);
        }
      }
      return keys;
    }();
    return controllers.contains(id);
  }

  namespace {
    // Settings whose allowed values depend on the given setting's value.
    const std::vector<const Setting*>& constrainedBy(std::string_view id) {
      static const auto index = [] {
        std::map<std::string, std::vector<const Setting*>, std::less<>> found;
        for (const auto& s : settings()) {
          if (!s.maxFrom.empty()) {
            found[s.maxFrom].push_back(&s);
          }
          for (const auto& rule : s.choiceWhen) {
            found[rule.when.key].push_back(&s);
          }
        }
        return found;
      }();
      static const std::vector<const Setting*> none;
      const auto it = index.find(id);
      return it == index.end() ? none : it->second;
    }
  } // namespace

  bool Model::allowed(const Setting& s, const Value& value) const {
    if (!s.maxFrom.empty()) {
      const int cap = std::get<int>(get(s.maxFrom));
      if (const auto* n = std::get_if<std::optional<int>>(&value); n && n->value_or(0) > cap) {
        return false;
      }
      if (const auto* n = std::get_if<int>(&value); n && *n > cap) {
        return false;
      }
    }
    return std::ranges::none_of(s.choiceWhen, [&](const ChoiceRule& rule) {
      return value == Value{rule.choice} && !matchesConditions({rule.when});
    });
  }

  void Model::syncAvatar() {
    auto& initial = m_initialProfile.at("profile.portrait");
    const std::string portrait = std::get<std::string>(get("shell.avatar_path")).empty() ? "Initials" : "Photo";
    if (initial != Value{portrait}) {
      initial = portrait;
      m_values["profile.portrait"] = portrait;
    }
  }

  void Model::applyEffects(const Setting& s) {
    if (s.effects & Effect::Avatar) {
      syncAvatar();
    }
    if (s.effects & Effect::KeybindModifier) {
      keybinds.setModifier(std::get<std::string>(get(s)));
    }
  }

  bool Model::supported(const Setting& s) const {
    if (s.surface()) {
      const auto& bar = surfaceProfile();
      const auto key = bar.monitorKeys.find(m_barScope);
      if (bar.name.contains('.') || (key != bar.monitorKeys.end() && key->second.contains('.'))) {
        return false;
      }
    }
    if (s.surface() || s.storage == Storage::Widget) {
      return barEdit(s) != BarEdit::Unsupported;
    }
    if (s.storage == Storage::Motion) {
      return state.find("shell.animation.enabled")->supported && state.find("animation.enabled")->supported;
    }
    return !s.scalar() || state.find(s.id)->supported;
  }

  // Keep the edited temperature and move its partner in the same save (desktop_store_test).
  bool Model::setTemperature(const Setting& s, const Value& value) {
    const auto* kelvin = std::get_if<int>(&value);
    if (!kelvin || *kelvin < s.minimum || *kelvin > s.maximum || !supported(s)) {
      return false;
    }
    const bool day = s.id == "nightlight.temperature_day";
    const auto other = day ? "nightlight.temperature_night" : "nightlight.temperature_day";
    const int limit = day ? *kelvin - s.step : *kelvin + s.step;
    const int current = std::get<int>(get(other));
    if ((day ? current > limit : current < limit) && !state.set(other, limit)) {
      return false;
    }
    return state.set(s.id, value);
  }

  bool Model::set(const Setting& s, Value value) {
    if (s.storage == Storage::Motion) {
      const auto* reduced = std::get_if<bool>(&value);
      return reduced
          && supported(s)
          && state.set("shell.animation.enabled", !*reduced)
          && state.set("animation.enabled", !*reduced);
    }
    if (s.scalar()) {
      if (s.source == ChoiceSource::Palettes
          && (!std::holds_alternative<std::string>(value)
              || !std::ranges::contains(palettes, std::get<std::string>(value)))) {
        return false;
      }
      if (!allowed(s, value)) {
        return false;
      }
      if (s.id == "nightlight.temperature_day" || s.id == "nightlight.temperature_night") {
        return setTemperature(s, value);
      }
      if (!state.set(s.id, value)) {
        return false;
      }
      for (const auto* dependent : constrainedBy(s.id)) {
        const auto& current = get(*dependent);
        if (allowed(*dependent, current)) {
          continue;
        }
        if (dependent->maxFrom == s.id && std::holds_alternative<std::optional<int>>(current)) {
          state.set(dependent->id, std::optional(std::get<int>(get(s))));
        } else {
          state.reset(dependent->id);
        }
      }
      applyEffects(s);
      return true;
    }
    if (value.index() != s.initial.index() && !(s.rulePattern() && std::holds_alternative<StringList>(value))) {
      return false;
    }
    if ((s.control == Control::Choice || s.control == Control::Segmented || s.control == Control::Application)
        && s.source != ChoiceSource::Outputs
        && !std::ranges::contains(
            s.source == ChoiceSource::DisplayModes ? displayChoices(s) : s.choices, std::get<std::string>(value)
        )) {
      return false;
    }
    if (s.control == Control::Length) {
      const auto n = parseLengthValue(std::get<std::string>(value));
      if (!n || *n > s.maximum) {
        return false;
      }
    }
    if (s.control == Control::OptionalStepper) {
      auto n = std::get<std::optional<int>>(value);
      if (n && (*n < s.minimum || *n > s.maximum)) {
        return false;
      }
    }
    if (std::holds_alternative<StringList>(value) && !s.choices.empty()) {
      std::set<std::string> seen;
      for (const auto& item : std::get<StringList>(value)) {
        if (!std::ranges::contains(s.choices, item) || !seen.insert(item).second) {
          return false;
        }
      }
    }
    if (s.control == Control::Range || s.control == Control::Stepper) {
      const int n = std::get<int>(value);
      if (n < s.minimum || n > s.maximum) {
        return false;
      }
    }
    if (auto it = collections.find(s.page); it != collections.end()) {
      auto& group = it->second;
      const bool draft = editingRule(s);
      if (!draft && group.entries.empty()) {
        return false;
      }
      auto& record = draft ? ruleDraft->entry : group.entries.at(group.selected);
      if (s.scratchpadName) {
        const auto& name = std::get<std::string>(value);
        if (scratchpadNameError(name)) {
          return false;
        }
        if (auto old = record.fields.find(s.id); old != record.fields.end()) {
          retargetScratchpad(std::get<std::string>(old->second), name);
        } else if (group.names().empty()) {
          retargetScratchpad("default", name);
        }
      } else if (group.kind == CollectionKind::Scratchpads && !record.fields.contains(group.labelKey)) {
        return false;
      } else if (
          s.control == Control::Scratchpad
          && !inherits(s, value)
          && !std::ranges::contains(scratchpadTargets(), std::get<std::string>(value))
      ) {
        return false;
      }
      if (inherits(s, value)) {
        record.resetField(s.id);
        return true;
      }
      record.fields[s.id] = std::move(value);
      return true;
    }
    if (s.storage == Storage::Output) {
      return setOutput(s, std::move(value));
    }
    if (s.storage == Storage::DesktopWidget) {
      if (m_selectedDesktopWidget >= desktopWidgets.size()) {
        return false;
      }
      desktopWidgets[m_selectedDesktopWidget].settings[s.id] = std::move(value);
      return true;
    }
    if (s.storage == Storage::Widget) {
      if (m_selectedWidget.empty() || !supported(s)) {
        return false;
      }
      auto& widget = m_barWidgets[m_selectedWidget];
      widget.values[s.id] = std::move(value);
      widget.fields[s.id] = BarEdit::Set;
      m_barsPending = true;
      return true;
    }
    if (s.surface()) {
      auto& profile = m_bars.at(m_bar);
      const auto& scope = m_barScope;
      if (!supported(s)) {
        return false;
      }
      profile.fields[scope][s.id] = BarEdit::Set;
      m_barsPending = true;
      if (scope.empty()) {
        profile.base[s.id] = std::move(value);
      } else {
        profile.overrides.at(scope)[s.id] = std::move(value);
      }
      return true;
    }
    m_values[s.id] = std::move(value);
    applyEffects(s);
    return true;
  }

  bool Model::changed(const Setting& s) const {
    if (s.storage == Storage::Motion) {
      return std::get<bool>(get(s))
          && (changed(setting("shell.animation.enabled")) || changed(setting("animation.enabled")));
    }
    if (s.scalar()) {
      return state.find(s.id)->overrideValue.has_value();
    }
    if (auto it = collections.find(s.page); it != collections.end()) {
      return it->second.changed();
    }
    if (auto initial = m_initialProfile.find(s.id); initial != m_initialProfile.end()) {
      return get(s) != initial->second;
    }
    if (s.surface() || s.storage == Storage::Widget) {
      const auto edit = barEdit(s);
      return edit == BarEdit::Saved || (edit == BarEdit::Set && (get(s) != s.initial || !m_barScope.empty()));
    }
    if (s.storage == Storage::Output) {
      if (page(s.page).extra == PageExtra::DisplayMap) {
        return displayDirty();
      }
      return !m_workspaceOutputs.empty() && m_workspaceOutputs[m_workspaceOutput].contains(s.id);
    }
    return get(s) != s.initial;
  }

  bool Model::resetPage(std::string_view id, std::string_view scratchpad, bool umbrielEditable) {
    const auto& target = page(id);
    const auto kind = collectionKind(id);
    // Scratchpad references cross these pages, so resetting one may need a replacement pad.
    if (target.view == PageView::Keybinds
        || kind == CollectionKind::WindowRules
        || kind == CollectionKind::Scratchpads) {
      return resetWithScratchpads(id, scratchpad);
    }
    if (auto group = collections.find(id); group != collections.end()) {
      group->second.reset();
      return true;
    }
    if (target.extra == PageExtra::DisplayMap) {
      if (umbrielEditable && !displayPreviewing()) {
        m_draft = {.outputs = std::vector<Values>(m_monitors.size())};
      }
      return true;
    }
    if (target.extra == PageExtra::BarManager) {
      auto& profile = m_bars.at(m_bar);
      const auto& scope = m_barScope;
      for (auto& [key, edit] : profile.fields[scope]) {
        if (edit == BarEdit::Unsupported) {
          continue;
        }
        edit = BarEdit::Reset;
        m_barsPending = true;
        if (scope.empty()) {
          profile.base.at(key) = setting(key).initial;
        } else {
          profile.overrides.at(scope).erase(key);
        }
      }
      return true;
    }
    if (target.extra == PageExtra::DesktopWidgets) {
      desktopWidgets.clear();
    }
    for (const auto& s : settings()) {
      if (s.page == id && (umbrielEditable || !s.usesUmbriel())) {
        if (s.storage == Storage::Output) {
          if (!m_workspaceOutputs.empty()) {
            m_workspaceOutputs[m_workspaceOutput].erase(s.id);
          }
          continue;
        }
        if (s.scalar()) {
          state.reset(s.id);
          applyEffects(s);
          continue;
        }
        if (s.storage == Storage::Motion) {
          if (supported(s) && std::get<bool>(get(s))) {
            state.reset("animation.enabled");
            state.reset("shell.animation.enabled");
          }
          continue;
        }
        auto initial = m_initialProfile.find(s.id);
        set(s, initial != m_initialProfile.end() ? initial->second : s.initial);
      }
    }
    return true;
  }

  std::size_t Model::changedCount(std::string_view id) const {
    std::size_t count = 0;
    for (const auto& s : settings()) {
      if (!collections.contains(s.page)
          && page(s.page).extra != PageExtra::DisplayMap
          && (id.empty() || s.page == id)
          && changed(s)) {
        ++count;
      }
    }
    for (const auto& [key, group] : collections) {
      if ((id.empty() || id == key) && group.changed()) {
        ++count;
      }
    }
    const auto* target = id.empty() ? nullptr : &page(id);
    const auto all = [&](auto test) { return !target || test(*target); };
    if (all([](const Page& p) { return p.extra == PageExtra::DisplayMap; })
        && (!m_draft.positions.empty()
            || std::ranges::any_of(m_draft.outputs, [](const auto& fields) { return !fields.empty(); }))) {
      ++count;
    }
    if (all([](const Page& p) { return p.view == PageView::Keybinds; }) && keybinds.changed()) {
      ++count;
    }
    if (all([](const Page& p) { return p.extra == PageExtra::DesktopWidgets; }) && !desktopWidgets.empty()) {
      ++count;
    }
    return count;
  }
} // namespace pollen
