#include "catalog/value_codec.h"
#include "model/model.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <sstream>

namespace pollen {
  void Monitor::setScale(double factor) {
    const auto& field = setting("output.scale");
    if (auto percent = displayValue(field, factor)) {
      scale = static_cast<float>(factor);
      defaults[field.id] = *percent;
    }
  }

  void Model::setMonitors(std::vector<Monitor> monitors) {
    m_monitors = std::move(monitors);
    if (!canSelectMonitorScope(m_barScope)) {
      m_barScope.clear();
    }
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

  StringList Model::displayChoices(const Setting& field) const {
    if (m_monitors.empty() || (field.id != "output.mode" && field.id != "output.refresh")) {
      return field.choices;
    }
    const auto& monitor = m_monitors[m_display];
    const auto& resolution = std::get<std::string>(get("output.mode"));
    StringList choices;
    for (const auto& mode : monitor.modes) {
      const auto& label = field.id == "output.mode" ? mode.resolution : mode.refresh;
      if (field.id == "output.refresh" && mode.resolution != resolution) {
        continue;
      }
      if (!label.empty() && !std::ranges::contains(choices, label)) {
        choices.push_back(label);
      }
    }
    return choices;
  }

  const Value& Model::outputValueAt(const Setting& field, std::size_t index) const {
    const auto& values = field.page == "displays" ? m_draft.outputs.at(index) : m_workspaceOutputs.at(index);
    if (auto it = values.find(field.id); it != values.end()) {
      return it->second;
    }
    const auto& inherited = m_defaultOutputs.outputs.at(index);
    // Resolution and refresh rate share one Umbriel mode string. A local mode replaces the entire pair.
    if (auto it = inherited.find(field.id);
        it != inherited.end() && !(field.id == "output.refresh" && values.contains("output.mode"))) {
      return it->second;
    }
    // Resetting a scale override must not pick up that same scale from the running output.
    if (field.id == "output.scale" && m_confirmed.outputs[index].contains(field.id)) {
      return field.initial;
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
    if (field.id == "output.refresh") {
      const auto& mode = std::get<std::string>(get("output.mode"));
      if (!mode.contains(" × ")) {
        return false;
      }
      m_draft.outputs[m_display]["output.mode"] = mode;
    }
    if (field.id == "output.mode") {
      auto& fields = m_draft.outputs[m_display];
      auto rate = std::get<std::string>(get("output.refresh"));
      fields[field.id] = std::move(value);
      auto rates = displayChoices(setting("output.refresh"));
      if (rates.empty()) {
        fields.erase("output.refresh");
      } else {
        fields["output.refresh"] = std::ranges::contains(rates, rate) ? rate : rates.front();
      }
      return true;
    }
    if (!display) {
      auto& workspace = m_workspaceOutputs[m_workspaceOutput];
      if (field.id == "output.workspaces") {
        // Umbriel accepts a minimum only in dynamic mode. See outputs() in umbriel_settings_test.
        if (value != Value{"Dynamic"}) {
          // An override cannot remove a minimum set in the base config, so Umbriel would reject every other mode.
          if (m_defaultOutputs.outputs[m_workspaceOutput].contains("output.min_workspaces")) {
            return false;
          }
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
        if (names.size() > static_cast<std::size_t>(setting("output.workspaces.count").maximum)
            || std::ranges::any_of(names, &std::string::empty)) {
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
      if (field.id == "output.workspaces.count" || field.id == "output.workspaces.names") {
        workspace["output.workspaces"] = field.id == "output.workspaces.count" ? "Fixed count" : "Named";
      }
    }
    if (field.id == "output.enabled") {
      return setDisplayEnabled(m_display, std::get<bool>(value));
    }
    if (display && (field.control == Control::Toggle || field.id == "output.scale")) {
      setDisplayOverride(m_display, field, std::move(value));
      return true;
    }
    auto& values = display ? m_draft.outputs[m_display] : m_workspaceOutputs[m_workspaceOutput];
    if (inherits(field, value)) {
      values.erase(field.id);
    } else {
      values[field.id] = std::move(value);
    }
    return true;
  }

  bool Model::displayEnabled(std::size_t index) const {
    return std::get<bool>(outputValueAt(setting("output.enabled"), index));
  }

  bool Model::canDisableDisplay(std::size_t index) const {
    for (std::size_t i = 0; i < m_monitors.size(); ++i) {
      if (i != index && displayEnabled(i)) {
        return true;
      }
    }
    return false;
  }

  void Model::setDisplayOverride(std::size_t index, const Setting& field, Value value) {
    auto& fields = m_draft.outputs[index];
    // Returning to an inherited value should leave no new override (displayPreview).
    fields.erase(field.id);
    if (outputValueAt(field, index) != value || m_confirmed.outputs[index].contains(field.id)) {
      fields[field.id] = std::move(value);
    }
  }

  bool Model::setDisplayEnabled(std::size_t index, bool enabled) {
    if (displayPreviewing() || index >= m_monitors.size() || (!enabled && !canDisableDisplay(index))) {
      return false;
    }
    setDisplayOverride(index, setting("output.enabled"), enabled);
    selectDisplay(enabled ? index : m_display);
    return true;
  }

  void Model::selectDisplay(std::size_t index) {
    if (index < m_monitors.size() && displayEnabled(index)) {
      m_display = index;
    } else if (!m_monitors.empty() && !displayEnabled(m_display)) {
      for (std::size_t i = 0; i < m_monitors.size(); ++i) {
        if (displayEnabled(i)) {
          m_display = i;
          break;
        }
      }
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
    selectDisplay(m_display);
  }

  void Model::discardDisplayDraft() { revertDisplays(); }

  std::vector<DisplayRect> Model::displayLayout() const {
    std::vector<DisplayRect> layout;
    std::optional<DisplayPosition> next;
    std::vector<std::size_t> automatic;
    bool reflow = m_draft.positions.size() < m_confirmed.positions.size();
    for (std::size_t i = 0; i < m_monitors.size(); ++i) {
      if (!displayEnabled(i)) {
        reflow |= m_monitors[i].position.has_value();
        continue;
      }
      const auto& monitor = m_monitors[i];
      const auto& mode = setting("output.mode");
      const auto& scale = setting("output.scale");
      const auto& transform = setting("output.transform");
      int width = monitor.width, height = monitor.height;
      const auto changed = [&](const Setting& field) {
        auto it = monitor.defaults.find(field.id);
        return outputValueAt(field, i) != (it == monitor.defaults.end() ? field.initial : it->second);
      };
      const bool rescaled = changed(scale);
      if (width <= 0 || height <= 0 || changed(mode) || rescaled || changed(transform)) {
        // Mode keywords use the current pixel size until the compositor chooses a new mode.
        auto parseMode = [&](const std::string& label) {
          std::istringstream input(label);
          std::string by;
          int w = 0, h = 0;
          if (!(input >> w >> by >> h) || by != "×" || w <= 0 || h <= 0) {
            return false;
          }
          const auto& orientation = std::get<std::string>(outputValueAt(transform, i));
          const auto rotation = std::ranges::find(transform.choices, orientation) - transform.choices.begin();
          if (rotation % 2 != 0) {
            std::swap(w, h);
          }
          // The output layout truncates fractional logical units. Rounding up leaves a pointer gap (displayLayout).
          // Retain the live scale's full precision when only the mode or orientation changed.
          const auto factor =
              rescaled ? static_cast<float>(std::get<int>(outputValueAt(scale, i))) / 100.F : monitor.scale;
          width = std::max(1, static_cast<int>(static_cast<float>(std::min(w, 16384)) / factor));
          height = std::max(1, static_cast<int>(static_cast<float>(std::min(h, 16384)) / factor));
          return true;
        };
        if (!parseMode(std::get<std::string>(outputValueAt(mode, i))) && monitor.defaults.contains("output.mode")) {
          parseMode(std::get<std::string>(monitor.defaults.at("output.mode")));
        }
        reflow = true;
      }
      if (width <= 0 || height <= 0) {
        continue;
      }
      auto& rect = layout.emplace_back(i, monitor.position.value_or(DisplayPosition{}), width, height);
      if (m_draft.positions.contains(i)) {
        rect.position = m_draft.positions.at(i);
      } else if (m_defaultOutputs.positions.contains(i)) {
        rect.position = m_defaultOutputs.positions.at(i);
      } else {
        automatic.push_back(layout.size() - 1);
        reflow |= !monitor.position;
        continue;
      }
      if (!next || rect.right() > next->x) {
        next = {rect.right(), rect.position.y};
      }
    }
    // Automatic outputs follow the rightmost explicit output in their live left-to-right order.
    if (reflow) {
      std::ranges::stable_sort(automatic, {}, [&](std::size_t slot) { return layout[slot].position.x; });
      for (auto slot : automatic) {
        auto& rect = layout[slot];
        rect.position = next.value_or(DisplayPosition{});
        next = {rect.right(), rect.position.y};
      }
    }
    return layout;
  }

  bool Model::moveDisplay(std::size_t index, DisplayPosition position) {
    if (displayPreviewing()) {
      return false;
    }
    const auto layout = displayLayout();
    const auto moving = std::ranges::find(layout, index, &DisplayRect::index);
    if (moving == layout.end() || moving->position == position) {
      return false;
    }
    // Once a screen is placed explicitly, automatic neighbours would move to its right.
    // Pin only those neighbours, leaving inherited positions alone (see outputs()).
    for (const auto& rect : layout) {
      if (!m_defaultOutputs.positions.contains(rect.index)) {
        m_draft.positions.try_emplace(rect.index, rect.position);
      }
    }
    m_draft.positions[index] = position;
    return true;
  }

  bool displaysConnected(const std::vector<DisplayRect>& layout) {
    if (layout.empty()) {
      return true;
    }
    std::vector<std::size_t> reached{0};
    for (std::size_t i = 0; i < reached.size(); ++i) {
      const auto& from = layout[reached[i]];
      for (std::size_t j = 0; j < layout.size(); ++j) {
        const auto& to = layout[j];
        const int x = std::min(from.right(), to.right()) - std::max(from.position.x, to.position.x);
        const int y = std::min(from.bottom(), to.bottom()) - std::max(from.position.y, to.position.y);
        // A shared corner alone gives the pointer no edge to cross.
        if (x >= 0 && y >= 0 && (x > 0 || y > 0) && !std::ranges::contains(reached, j)) {
          reached.push_back(j);
        }
      }
    }
    return reached.size() == layout.size();
  }

  DisplayPosition snapDisplay(
      const std::vector<DisplayRect>& layout, const DisplayRect& moving, DisplayPosition target, int tolerance
  ) {
    auto best = moving.position;
    auto distance = std::numeric_limits<double>::infinity();
    // When crossing the other screen, compare distances as fractions of the
    // combined dimensions. A horizontal drag across a wide monitor should
    // land on its far side, even when the top edge is closer (dragDisplay).
    double aspect = 1;
    if (layout.size() == 2) {
      const auto& other = layout[0].index == moving.index ? layout[1] : layout[0];
      if (target.x < other.right()
          && target.x + moving.width > other.position.x
          && target.y < other.bottom()
          && target.y + moving.height > other.position.y) {
        aspect = static_cast<double>(moving.width + other.width) / (moving.height + other.height);
      }
    }
    auto consider = [&](DisplayPosition position) {
      const auto d = std::hypot(position.x - target.x, (position.y - target.y) * aspect);
      if (d >= distance || std::abs(position.x) > 100000 || std::abs(position.y) > 100000) {
        return;
      }
      for (const auto& rect : layout) {
        if (rect.index != moving.index
            && position.x < rect.right()
            && position.x + moving.width > rect.position.x
            && position.y < rect.bottom()
            && position.y + moving.height > rect.position.y) {
          return;
        }
      }
      distance = d;
      best = position;
    };
    // Keep an edge in common for pointer travel. Along it, align starts, centres or ends when close.
    auto align = [tolerance](int value, int size, int start, int end) {
      const int overlap = std::clamp(tolerance, 1, std::min(size, end - start));
      const int anchors[]{start, (start + end - size) / 2, end - size};
      const auto nearest = std::ranges::min(anchors, {}, [value](int a) { return std::abs(value - a); });
      return std::abs(value - nearest) <= tolerance ? nearest
                                                    : std::clamp(value, start - size + overlap, end - overlap);
    };
    for (const auto& rect : layout) {
      if (rect.index == moving.index) {
        continue;
      }
      const int x = align(target.x, moving.width, rect.position.x, rect.right());
      const int y = align(target.y, moving.height, rect.position.y, rect.bottom());
      consider({rect.position.x - moving.width, y});
      consider({rect.right(), y});
      consider({x, rect.position.y - moving.height});
      consider({x, rect.bottom()});
    }
    return best;
  }
} // namespace pollen
