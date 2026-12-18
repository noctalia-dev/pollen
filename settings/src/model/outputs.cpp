#include "model/model.h"
#include "umbriel/values.h"

#include <algorithm>
#include <set>

namespace pollen {
  void Model::setMonitors(std::vector<Monitor> monitors) {
    m_monitors = std::move(monitors);
    m_display = m_workspaceOutput = 0;
    loadOutputs({.outputs = std::vector<Values>(m_monitors.size())}, std::vector<Values>(m_monitors.size()));
  }

  StringList Model::outputNames() const {
    StringList names;
    for (const auto& monitor : m_monitors) {
      names.push_back(monitor.name);
    }
    return names;
  }

  void Model::loadOutputs(Displays displays, std::vector<Values> workspaces, Displays inherited) {
    m_defaultOutputs = std::move(inherited);
    m_defaultOutputs.outputs.resize(m_monitors.size());
    m_confirmed = std::move(displays);
    m_workspaceOutputs = std::move(workspaces);
    discardDisplayDraft();
  }

  const Value& Model::outputValue(const Setting& field) const {
    if (m_monitors.empty()) {
      return field.initial;
    }
    return outputValueAt(field, field.page == "displays" ? m_display : m_workspaceOutput);
  }

  const Value& Model::outputValueAt(const Setting& field, std::size_t index) const {
    const auto& values = field.page == "displays" ? m_draft.outputs.at(index) : m_workspaceOutputs.at(index);
    if (auto it = values.find(field.id); it != values.end()) {
      return it->second;
    }
    const auto& inherited = m_defaultOutputs.outputs.at(index);
    if (auto it = inherited.find(field.id); it != inherited.end()) {
      return it->second;
    }
    const auto& defaults = m_monitors.at(index).defaults;
    auto it = defaults.find(field.id);
    return it != defaults.end() ? it->second : field.initial;
  }

  bool Model::setOutput(const Setting& field, Value value) {
    if (m_monitors.empty()) {
      return false;
    }
    const bool display = field.page == "displays";
    if (display && displayPreviewing()) {
      return false;
    }
    if (field.id == "output.refresh"
        && !m_draft.outputs[m_display].contains("output.mode")
        && !m_monitors[m_display].defaults.contains("output.mode")) {
      return false;
    }
    if (!display) {
      auto& workspace = m_workspaceOutputs[m_workspaceOutput];
      if (field.id == "output.workspaces") {
        // Umbriel accepts a minimum only in dynamic mode. See outputs() in umbriel_settings_test.
        if (value != Value{"Dynamic"}) {
          workspace.erase("output.min_workspaces");
        }
        if (value != Value{"Fixed count"}) {
          workspace.erase("output.workspaces.count");
        }
        if (value != Value{"Named"}) {
          workspace.erase("output.workspaces.names");
        }
      }
      if (field.id == "output.min_workspaces" && get("output.workspaces") != Value{"Dynamic"}) {
        return false;
      }
      if (field.id == "output.workspaces.names") {
        const auto& names = std::get<StringList>(value);
        if (names.size() > 64 || std::ranges::any_of(names, &std::string::empty)) {
          return false;
        }
        std::set<std::string> seen(names.begin(), names.end());
        if (seen.size() != names.size()) {
          return false;
        }
        for (std::size_t i = 0; i < m_workspaceOutputs.size(); ++i) {
          if (i == m_workspaceOutput || outputValueAt(setting("output.workspaces"), i) != Value{"Named"}) {
            continue;
          }
          for (const auto& name : std::get<StringList>(outputValueAt(field, i))) {
            if (seen.contains(name)) {
              return false;
            }
          }
        }
      }
    }
    if (field.id == "output.enabled" && !std::get<bool>(value)) {
      bool anotherEnabled = false;
      for (std::size_t i = 0; i < m_draft.outputs.size(); ++i) {
        if (i != m_display && std::get<bool>(outputValueAt(field, i))) {
          anotherEnabled = true;
        }
      }
      if (!anotherEnabled) {
        return false;
      }
    }
    if (field.id == "output.focus_at_startup" && std::get<bool>(value)) {
      for (auto& output : m_draft.outputs) {
        output.erase(field.id);
      }
    }
    auto& values = display ? m_draft.outputs[m_display] : m_workspaceOutputs[m_workspaceOutput];
    if (umbriel::inherits(field, value)) {
      values.erase(field.id);
    } else {
      values[field.id] = std::move(value);
    }
    return true;
  }

  void Model::selectDisplay(std::size_t index) {
    if (index < m_monitors.size()) {
      m_display = index;
    }
  }

  bool Model::displayDirty() const { return m_draft != m_confirmed; }
  bool Model::beginDisplayPreview() {
    if (!displayDirty() || displayPreviewing()) {
      return false;
    }
    m_previewing = true;
    return true;
  }
  void Model::keepDisplays() {
    if (m_previewing) {
      m_confirmed = m_draft;
    }
    m_previewing = false;
  }
  void Model::revertDisplays() {
    m_previewing = false;
    m_draft = m_confirmed;
  }
  void Model::discardDisplayDraft() { revertDisplays(); }

  bool Model::reversedDisplays() const {
    const auto& positions = m_draft.positions.empty() ? m_defaultOutputs.positions : m_draft.positions;
    return positions.size() == 2 && positions[0].first > positions[1].first;
  }
  bool Model::swapDisplays() {
    if (displayPreviewing() || m_monitors.size() != 2) {
      return false;
    }
    const auto first = reversedDisplays() ? 0U : 1U;
    if (m_monitors[first].width <= 0) {
      return false;
    }
    m_draft.positions.resize(2);
    m_draft.positions[first] = {0, 0};
    m_draft.positions[1 - first] = {m_monitors[first].width, 0};
    return true;
  }
} // namespace pollen
