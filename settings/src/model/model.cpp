#include "model/model.h"

#include "umbriel/values.h"

#include <algorithm>
#include <ranges>
#include <set>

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
      if (s.globalOverride() || collections.contains(s.page) || s.page == "panels" || s.page == "dock") {
        continue;
      }
      if (!s.id.starts_with("output.")) {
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
      const bool draft = s.page == "rules" && ruleDraft;
      if (!draft && group.entries.empty()) {
        return s.initial;
      }
      const auto& fields = draft ? ruleDraft->entry.fields : group.entries.at(group.selected).fields;
      auto value = fields.find(s.id);
      return value == fields.end() ? s.initial : value->second;
    }
    if (s.id.starts_with("output.")) {
      return outputValue(s);
    }
    if (s.page == "desktop-widget") {
      if (m_selectedDesktopWidget >= desktopWidgets.size()) {
        return s.initial;
      }
      const auto& values = desktopWidgets[m_selectedDesktopWidget].settings;
      auto it = values.find(s.id);
      return it == values.end() ? s.initial : it->second;
    }
    if (s.page == "widget") {
      auto it = m_widgetValues.find(m_selectedWidget);
      if (it != m_widgetValues.end()) {
        auto value = it->second.find(s.id);
        if (value != it->second.end()) {
          return value->second;
        }
      }
      return s.initial;
    }
    if (s.page == "panels" || s.page == "dock") {
      const bool dock = s.page == "dock";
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

  bool Model::set(const Setting& s, Value value) {
    if (s.globalOverride()) {
      if (s.id == "appearance.title_bar.button_size"
          && std::holds_alternative<std::optional<int>>(value)
          && std::get<std::optional<int>>(value).value_or(0) > std::get<int>(get("appearance.title_bar.height"))) {
        return false;
      }
      if (s.id == "animation.workspaces.style"
          && value == Value{"Reveal"}
          && std::get<std::string>(get("animation.workspaces.effect")).empty()) {
        return false;
      }
      if (!registry.set(s.id, value)) {
        return false;
      }
      if (s.id == "general.mod_key") {
        bindings.setModifier(std::get<std::string>(get(s)));
      }
      if (s.id == "appearance.title_bar.height") {
        const auto size = std::get<std::optional<int>>(get("appearance.title_bar.button_size"));
        if (size && *size > std::get<int>(value)) {
          registry.set("appearance.title_bar.button_size", std::optional(std::get<int>(value)));
        }
      }
      if (s.id == "animation.workspaces.effect" && std::get<std::string>(value).empty()) {
        registry.reset("animation.workspaces.style");
      }
      if (s.id == "animation.enabled") {
        updateMotion();
      }
      return true;
    }
    if (value.index() != s.initial.index() && !(s.windowPattern() && std::holds_alternative<StringList>(value))) {
      return false;
    }
    if ((s.control == Control::Choice || s.control == Control::Segmented || s.control == Control::Application)
        && !s.outputSelector()
        && !std::ranges::contains(s.choices, std::get<std::string>(value))) {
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
      const bool draft = s.page == "rules" && ruleDraft;
      if (!draft && group.entries.empty()) {
        return false;
      }
      auto& record = draft ? ruleDraft->entry : group.entries.at(group.selected);
      if (record.defaults && s.id.contains("[].match.")) {
        return false;
      }
      if (s.id == "scratchpad[].name") {
        const auto& name = std::get<std::string>(value);
        if (scratchpadNameError(name)) {
          return false;
        }
        if (auto old = record.fields.find(s.id); old != record.fields.end()) {
          retargetScratchpad(std::get<std::string>(old->second), name);
        } else if (group.names().empty()) {
          retargetScratchpad("default", name);
        }
      } else if (s.page == "scratchpads" && !record.fields.contains(group.labelKey)) {
        return false;
      } else if (
          s.id == "window_rule[].default_scratchpad"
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
      if (record.defaults && record.fields == *record.defaults) {
        record.source.reset();
      }
      return true;
    }
    if (s.id.starts_with("output.")) {
      return setOutput(s, std::move(value));
    }
    if (s.page == "desktop-widget") {
      if (m_selectedDesktopWidget >= desktopWidgets.size()) {
        return false;
      }
      desktopWidgets[m_selectedDesktopWidget].settings[s.id] = std::move(value);
      return true;
    }
    if (s.page == "widget") {
      if (m_selectedWidget.empty()) {
        return false;
      }
      m_widgetValues[m_selectedWidget][s.id] = std::move(value);
      return true;
    }
    if (s.page == "panels" || s.page == "dock") {
      const bool dock = s.page == "dock";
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
    if (s.id == "accessibility.reduce_motion") {
      const bool enabled = !std::get<bool>(m_values.at(s.id));
      m_values["shell.animation.enabled"] = enabled;
      registry.set("animation.enabled", enabled);
    }
    if (s.id == "shell.animation.enabled") {
      updateMotion();
    }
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
    if (auto it = collections.find(s.page); it != collections.end() && it->second.fixedMatch()) {
      const auto& record = it->second.entries[it->second.selected];
      return record.defaults->contains(s.id) ? get(s) != record.defaults->at(s.id) : record.fields.contains(s.id);
    }
    if (auto initial = m_initialProfile.find(s.id); initial != m_initialProfile.end()) {
      return get(s) != initial->second;
    }
    if (s.page == "panels" || s.page == "dock") {
      const bool dock = s.page == "dock";
      return monitorScope(dock).empty() ? get(s) != s.initial : !inherited(s);
    }
    if (s.id.starts_with("output.")) {
      if (s.page == "displays") {
        return displayDirty();
      }
      return !m_workspaceOutputs.empty() && m_workspaceOutputs[m_workspaceOutput].contains(s.id);
    }
    return get(s) != s.initial;
  }
  bool Model::resetPage(std::string_view id, std::string_view scratchpad) {
    if (id == "scratchpads") {
      for (const auto& name : collections.at("scratchpads").names()) {
        retargetScratchpad(name, "default");
      }
    }
    if (auto group = collections.find(id); group != collections.end()) {
      std::erase_if(group->second.entries, [](const Record& entry) { return !entry.defaults; });
      for (auto& entry : group->second.entries) {
        entry.restore();
      }
      group->second.selected = 0;
      return true;
    }
    if (id == "displays") {
      discardDisplayDraft();
      return true;
    }
    if (id == "panels" || id == "dock") {
      const bool dock = id == "dock";
      auto& profile = mutableSurfaceProfile(dock);
      const auto scope = monitorScope(dock);
      if (scope.empty()) {
        profile.base = defaultSurface(dock, profile.name).base;
      } else {
        profile.overrides.at(scope).clear();
      }
      return true;
    }
    if (id == "desktop-widgets") {
      desktopWidgets.clear();
    }
    if (id == "shortcuts") {
      const auto names = scratchpadTargets();
      if (names.size() == 1) {
        scratchpad = names.front();
      } else if (!std::ranges::contains(names, scratchpad)) {
        return false;
      }
      bindings.reset();
      if (scratchpad != "default") {
        bindings.retargetScratchpad("default", scratchpad);
      }
    }
    for (const auto& s : settings()) {
      if (s.page == id) {
        if (s.id.starts_with("output.")) {
          if (!m_workspaceOutputs.empty()) {
            m_workspaceOutputs[m_workspaceOutput].erase(s.id);
          }
          continue;
        }
        if (s.globalOverride()) {
          registry.reset(s.id);
          if (s.id == "general.mod_key") {
            bindings.setModifier(std::get<std::string>(get(s)));
          }
          if (s.id == "animation.enabled") {
            updateMotion();
          }
          continue;
        }
        if (s.id == "accessibility.reduce_motion") {
          if (std::get<bool>(get(s))) {
            registry.reset("animation.enabled");
            set(setting("shell.animation.enabled"), true);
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
      if (!collections.contains(s.page) && s.page != "displays" && (id.empty() || s.page == id) && changed(s)) {
        ++count;
      }
    }
    for (const auto& [key, group] : collections) {
      if ((id.empty() || id == key) && std::ranges::any_of(group.entries, &Record::changed)) {
        ++count;
      }
    }
    if ((id.empty() || id == "displays") && displayDirty()) {
      ++count;
    }
    if ((id.empty() || id == "shortcuts") && bindings.changed()) {
      ++count;
    }
    if ((id.empty() || id == "desktop-widgets") && !desktopWidgets.empty()) {
      ++count;
    }
    return count;
  }
} // namespace pollen
