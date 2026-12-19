#include "model/model.h"

#include <algorithm>
#include <cctype>
#include <ranges>

namespace pollen {
  void Model::addDesktopWidget(std::string type) {
    std::string id = type;
    for (int n = 2; std::ranges::any_of(desktopWidgets, [&](const auto& w) { return w.id == id; }); ++n) {
      id = type + "_" + std::to_string(n);
    }
    DesktopWidget widget;
    widget.id = std::move(id);
    widget.type = std::move(type);
    widget.x = 320 + static_cast<int>(desktopWidgets.size() % 4) * 200;
    widget.y = 200 + static_cast<int>(desktopWidgets.size() / 4) * 180;
    desktopWidgets.push_back(std::move(widget));
  }

  bool Model::moveWidget(std::string_view source, std::size_t index, std::string_view target, std::size_t insertion) {
    auto valid = [](std::string_view id) { return std::ranges::contains(barSlots, id, &BarSlot::id); };
    if (!valid(source) || !valid(target)) {
      return false;
    }
    auto from = std::get<StringList>(get(source));
    if (index >= from.size()) {
      return false;
    }
    auto into = source == target ? from : std::get<StringList>(get(target));
    if (insertion > into.size()) {
      return false;
    }
    if (source == target) {
      if (insertion == index || insertion == index + 1) {
        return false;
      }
      auto item = std::move(from[index]);
      from.erase(from.begin() + static_cast<std::ptrdiff_t>(index));
      if (insertion > index) {
        --insertion;
      }
      from.insert(from.begin() + static_cast<std::ptrdiff_t>(insertion), std::move(item));
      return set(setting(source), std::move(from));
    }
    if (std::ranges::contains(into, from[index])) {
      return false;
    }
    auto item = std::move(from[index]);
    from.erase(from.begin() + static_cast<std::ptrdiff_t>(index));
    into.insert(into.begin() + static_cast<std::ptrdiff_t>(insertion), std::move(item));
    set(setting(source), std::move(from));
    set(setting(target), std::move(into));
    return true;
  }

  std::string Model::widgetType(std::string_view name) const {
    auto it = m_widgetTypes.find(name);
    return it != m_widgetTypes.end() ? it->second : std::string(name);
  }

  std::string Model::addWidget(std::string type) {
    std::string name = type;
    auto used = [&](std::string_view candidate) {
      if (m_widgetTypes.contains(candidate)) {
        return true;
      }
      for (const auto& bar : m_bars) {
        for (const auto& slot : barSlots) {
          const std::string key(slot.id);
          if (std::ranges::contains(std::get<StringList>(bar.base.at(key)), candidate)) {
            return true;
          }
          for (const auto& [_, scope] : bar.overrides) {
            if (scope.contains(key) && std::ranges::contains(std::get<StringList>(scope.at(key)), candidate)) {
              return true;
            }
          }
        }
      }
      return false;
    };
    for (int i = 2; used(name); ++i) {
      name = type + "_" + std::to_string(i);
    }
    m_widgetTypes[name] = std::move(type);
    return name;
  }

  void Model::resetWidget() { m_widgetValues.erase(m_selectedWidget); }

  SurfaceProfile Model::defaultSurface(bool dock, std::string name) {
    SurfaceProfile p{.name = std::move(name), .base = {}, .overrides = {}};
    for (const auto& s : settings()) {
      if (s.storage == (dock ? Storage::Dock : Storage::Bar)) {
        p.base.emplace(s.id, s.initial);
      }
    }
    return p;
  }

  SurfaceProfile& Model::mutableSurfaceProfile(bool dock) { return dock ? m_dock : m_bars.at(m_bar); }

  const SurfaceProfile& Model::surfaceProfile(bool dock) const { return dock ? m_dock : m_bars.at(m_bar); }

  std::string Model::monitorScope(bool dock) const { return dock ? m_dockScope : m_barScope; }

  void Model::selectMonitorScope(bool dock, std::string scope) {
    if (scope.empty() || surfaceProfile(dock).overrides.contains(scope)) {
      (dock ? m_dockScope : m_barScope) = std::move(scope);
    }
  }

  bool Model::addMonitorOverride(bool dock, std::string monitor) {
    if (monitor.empty()) {
      return false;
    }
    auto& overrides = mutableSurfaceProfile(dock).overrides;
    if (!overrides.try_emplace(monitor).second) {
      return false;
    }
    selectMonitorScope(dock, std::move(monitor));
    return true;
  }

  void Model::removeMonitorOverride(bool dock) {
    mutableSurfaceProfile(dock).overrides.erase(monitorScope(dock));
    selectMonitorScope(dock, {});
  }

  bool Model::inherited(const Setting& s) const {
    if (!s.surface()) {
      return false;
    }
    const bool dock = s.storage == Storage::Dock;
    const auto scope = monitorScope(dock);
    return !scope.empty() && !surfaceProfile(dock).overrides.at(scope).contains(s.id);
  }

  void Model::resetInherited(const Setting& s) {
    const bool dock = s.storage == Storage::Dock;
    const auto scope = monitorScope(dock);
    if (!scope.empty()) {
      mutableSurfaceProfile(dock).overrides.at(scope).erase(s.id);
    }
  }

  void Model::selectBar(std::size_t index) {
    if (index < m_bars.size()) {
      m_bar = index;
      m_barScope.clear();
    }
  }

  namespace {
    bool validBarName(std::string_view n) {
      return !n.empty()
          && std::ranges::all_of(n, [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
    }
  } // namespace

  bool Model::addBar(std::string name) {
    if (!validBarName(name) || std::ranges::any_of(m_bars, [&](const auto& b) { return b.name == name; })) {
      return false;
    }
    m_bars.push_back(defaultSurface(false, std::move(name)));
    selectBar(m_bars.size() - 1);
    return true;
  }

  bool Model::renameBar(std::string name) {
    if (!validBarName(name)
        || std::ranges::any_of(m_bars, [&](const auto& b) { return &b != &m_bars[m_bar] && b.name == name; })) {
      return false;
    }
    m_bars[m_bar].name = std::move(name);
    return true;
  }

  bool Model::deleteBar() {
    if (m_bars.size() == 1) {
      return false;
    }
    m_bars.erase(m_bars.begin() + static_cast<std::ptrdiff_t>(m_bar));
    selectBar(std::min(m_bar, m_bars.size() - 1));
    return true;
  }

  bool Model::moveBar(int offset) {
    auto target = static_cast<std::ptrdiff_t>(m_bar) + offset;
    if (target < 0 || target >= static_cast<std::ptrdiff_t>(m_bars.size())) {
      return false;
    }
    std::swap(m_bars[m_bar], m_bars[static_cast<std::size_t>(target)]);
    m_bar = static_cast<std::size_t>(target);
    return true;
  }

} // namespace pollen
