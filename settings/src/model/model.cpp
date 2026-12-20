#include "model/model.h"

#include "backends/umbriel/values.h"

#include <algorithm>
#include <map>
#include <ranges>
#include <set>
#include <unordered_set>

namespace pollen {
  Model::Model(Profile profile) {
    m_bars.push_back(defaultSurface(false, "default"));
    m_widgetTypes = {{"cpu", "sysmon"},           {"date", "clock"},        {"input_volume", "volume"},
                     {"output_volume", "volume"}, {"network_rx", "sysmon"}, {"network_tx", "sysmon"},
                     {"ram", "sysmon"},           {"temp", "sysmon"}};
    m_widgetValues["date"]["widget.clock.format"] = std::string("{:%a %d %b}");
    m_widgetValues["input_volume"]["widget.volume.device"] = std::string("Input");
    m_widgetValues["output_volume"]["widget.volume.device"] = std::string("Output");
    m_dock = defaultSurface(true, "dock");
    for (const auto& s : settings()) {
      if (s.storage == Storage::Local || s.usesDesktop()) {
        m_values.emplace(s.id, s.initial);
      }
    }
    m_initialProfile["profile.display_name"] = std::move(profile.displayName);
    m_initialProfile["profile.portrait"] = std::string(profile.picture.empty() ? "Initials" : "Photo");
    m_initialProfile["shell.avatar_path"] = std::move(profile.picture);
    resetPage("profile");
  }

  const Value& Model::get(const Setting& s) const {
    if (s.globalOverride()) {
      return registry.find(s.id)->displayed;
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
      auto it = m_widgetValues.find(m_selectedWidget);
      if (it != m_widgetValues.end()) {
        auto value = it->second.find(s.id);
        if (value != it->second.end()) {
          return value->second;
        }
      }
      return s.initial;
    }
    if (s.surface()) {
      const bool dock = s.storage == Storage::Dock;
      const auto& profile = surfaceProfile(dock);
      auto it = profile.overrides.find(monitorScope(dock));
      if (it != profile.overrides.end()) {
        auto value = it->second.find(s.id);
        if (value != it->second.end()) {
          return value->second;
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
    return matchesConditions(s.visibleWhen);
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
          for (const auto& c : s.visibleWhen) {
            keys.insert(c.key);
          }
          for (const auto& c : s.enabledWhen) {
            keys.insert(c.key);
          }
        }
      };
      collect(settings());
      collect(widgetSettings());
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

  void Model::applyEffects(const Setting& s) {
    if (s.effects & Effect::KeybindModifier) {
      keybinds.setModifier(std::get<std::string>(get(s)));
    }
    if (s.effects & Effect::Motion) {
      if (s.affectsCompositor) {
        // Reduce motion drives both motion switches.
        const bool enabled = !std::get<bool>(get(s));
        m_values["shell.animation.enabled"] = enabled;
        registry.set("animation.enabled", enabled);
      } else {
        updateMotion();
      }
    }
  }

  bool Model::set(const Setting& s, Value value) {
    if (s.globalOverride()) {
      if (!allowed(s, value) || !registry.set(s.id, value)) {
        return false;
      }
      for (const auto* dependent : constrainedBy(s.id)) {
        const auto& current = get(*dependent);
        if (allowed(*dependent, current)) {
          continue;
        }
        if (dependent->maxFrom == s.id && std::holds_alternative<std::optional<int>>(current)) {
          registry.set(dependent->id, std::optional(std::get<int>(get(s))));
        } else {
          registry.reset(dependent->id);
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
          && !umbriel::inherits(s, value)
          && !std::ranges::contains(scratchpadTargets(), std::get<std::string>(value))
      ) {
        return false;
      }
      if (umbriel::inherits(s, value)) {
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
      if (m_selectedWidget.empty()) {
        return false;
      }
      m_widgetValues[m_selectedWidget][s.id] = std::move(value);
      return true;
    }
    if (s.surface()) {
      const bool dock = s.storage == Storage::Dock;
      auto& profile = mutableSurfaceProfile(dock);
      const auto scope = monitorScope(dock);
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

  void Model::updateMotion() {
    m_values["accessibility.reduce_motion"] =
        !std::get<bool>(get("shell.animation.enabled")) && !std::get<bool>(get("animation.enabled"));
  }

  bool Model::changed(const Setting& s) const {
    if (s.globalOverride()) {
      return registry.find(s.id)->overrideValue.has_value();
    }
    if (auto it = collections.find(s.page); it != collections.end()) {
      return it->second.changed();
    }
    if (s.usesDesktop()) {
      if (auto it = desktopState.find(s.id); it != desktopState.end()) {
        return it->second.overridden || get(s) != it->second.saved;
      }
    }
    if (auto initial = m_initialProfile.find(s.id); initial != m_initialProfile.end()) {
      return get(s) != initial->second;
    }
    if (s.surface()) {
      const bool dock = s.storage == Storage::Dock;
      return monitorScope(dock).empty() ? get(s) != s.initial : !inherited(s);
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
    if (target.extra == PageExtra::BarManager || target.extra == PageExtra::DockManager) {
      const bool dock = target.extra == PageExtra::DockManager;
      auto& profile = mutableSurfaceProfile(dock);
      const auto scope = monitorScope(dock);
      if (scope.empty()) {
        profile.base = defaultSurface(dock, profile.name).base;
      } else {
        profile.overrides.at(scope).clear();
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
        if (s.globalOverride()) {
          registry.reset(s.id);
          applyEffects(s);
          continue;
        }
        if ((s.effects & Effect::Motion) && s.affectsCompositor) {
          // Reduce motion is derived; resetting it turns both motion switches back on.
          if (std::get<bool>(get(s))) {
            registry.reset("animation.enabled");
            set(setting("shell.animation.enabled"), true);
          }
          continue;
        }
        // The desktop supplies inherited values only after accepting the reset.
        if (s.usesDesktop() && desktopState.contains(s.id)) {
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
