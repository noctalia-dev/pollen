#include "model/model.h"
#include "pollen-desktop-ipc/bar.h"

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
    if (name.starts_with(desktop::ipc::kCapsuleGroupTokenPrefix) || name.contains('.')) {
      return {};
    }
    auto it = m_barWidgets.find(name);
    return it != m_barWidgets.end() && !it->second.type.empty() ? it->second.type : std::string(name);
  }

  std::string Model::addWidget(std::string type) {
    std::string name = type;
    auto used = [&](std::string_view candidate) {
      if (m_barWidgets.contains(candidate)) {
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
    m_barWidgets.emplace(name, BarWidget{.type = std::move(type), .added = true});
    m_barsPending = true;
    return name;
  }

  void Model::resetWidget() {
    auto it = m_barWidgets.find(m_selectedWidget);
    if (it == m_barWidgets.end()) {
      return;
    }
    for (auto& [id, edit] : it->second.fields) {
      if (edit != BarEdit::Unsupported) {
        edit = BarEdit::Reset;
        it->second.values.erase(id);
        m_barsPending = true;
      }
    }
  }

  void Model::loadBars(std::vector<SurfaceProfile> bars, BarWidgets widgets, SurfaceProfile dock) {
    m_dock = std::move(dock);
    if (!m_dock.overrides.contains(m_dockScope)) {
      m_dockScope.clear();
    }
    const auto selected = std::ranges::find(bars, surfaceProfile(false).name, &SurfaceProfile::name);
    m_bar = selected == bars.end() ? 0 : static_cast<std::size_t>(selected - bars.begin());
    m_bars = std::move(bars);
    m_barWidgets = std::move(widgets);
    m_barsPending = false;
    if (!surfaceProfile(false).overrides.contains(m_barScope)) {
      m_barScope.clear();
    }
    if (!m_selectedWidget.empty() && std::ranges::none_of(barSlots, [this](const BarSlot& slot) {
          return std::ranges::contains(std::get<StringList>(get(slot.id)), m_selectedWidget);
        })) {
      m_selectedWidget.clear();
    }
  }

  std::optional<BarEdit> Model::barEdit(const Setting& field) const {
    const auto find = [&](const BarFields& fields) -> std::optional<BarEdit> {
      auto it = fields.find(field.id);
      return it == fields.end() ? std::nullopt : std::optional(it->second);
    };
    if (field.storage == Storage::Widget) {
      auto it = m_barWidgets.find(m_selectedWidget);
      return it == m_barWidgets.end() ? std::nullopt : find(it->second.fields);
    }
    const bool dock = field.storage == Storage::Dock;
    const auto& bar = surfaceProfile(dock);
    const auto it = bar.fields.find(monitorScope(dock));
    return it == bar.fields.end() ? std::nullopt : find(it->second);
  }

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
    if (monitor.empty() || monitor.contains('.') || surfaceProfile(dock).name.contains('.')) {
      return false;
    }
    auto& overrides = mutableSurfaceProfile(dock).overrides;
    if (!overrides.try_emplace(monitor).second) {
      return false;
    }
    m_barsPending = true;
    selectMonitorScope(dock, std::move(monitor));
    return true;
  }

  void Model::removeMonitorOverride(bool dock) {
    auto& profile = mutableSurfaceProfile(dock);
    const auto scope = monitorScope(dock);
    if (scope.empty() || profile.fileMonitors.contains(scope) || (!dock && profile.name.contains('.'))) {
      return;
    }
    profile.overrides.erase(scope);
    profile.fields.erase(scope);
    m_barsPending = true;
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

  bool Model::canResetInherited(const Setting& s) const { return supported(s) && changed(s); }

  void Model::resetInherited(const Setting& s) {
    const bool dock = s.storage == Storage::Dock;
    const auto scope = monitorScope(dock);
    if (!scope.empty() && canResetInherited(s)) {
      auto& profile = mutableSurfaceProfile(dock);
      profile.overrides.at(scope).erase(s.id);
      profile.fields[scope][s.id] = BarEdit::Reset;
      m_barsPending = true;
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
          && n != "order"
          && std::ranges::all_of(n, [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
    }
  } // namespace

  bool Model::addBar(std::string name) {
    if (!validBarName(name) || std::ranges::any_of(m_bars, [&](const auto& b) { return b.name == name; })) {
      return false;
    }
    m_bars.push_back(defaultSurface(false, std::move(name)));
    m_barsPending = true;
    selectBar(m_bars.size() - 1);
    return true;
  }

  bool Model::renameBar(std::string name) {
    if (m_bars[m_bar].fromFile || !validBarName(name) || std::ranges::any_of(m_bars, [&](const auto& b) {
          return &b != &m_bars[m_bar] && b.name == name;
        })) {
      return false;
    }
    m_bars[m_bar].name = std::move(name);
    m_barsPending = true;
    return true;
  }

  bool Model::deleteBar() {
    if (m_bars.size() == 1 || m_bars[m_bar].fromFile) {
      return false;
    }
    m_bars.erase(m_bars.begin() + static_cast<std::ptrdiff_t>(m_bar));
    m_barsPending = true;
    selectBar(std::min(m_bar, m_bars.size() - 1));
    return true;
  }

  bool Model::moveBar(int offset) {
    auto target = static_cast<std::ptrdiff_t>(m_bar) + offset;
    if (target < 0 || target >= static_cast<std::ptrdiff_t>(m_bars.size())) {
      return false;
    }
    std::swap(m_bars[m_bar], m_bars[static_cast<std::size_t>(target)]);
    m_barsPending = true;
    m_bar = static_cast<std::size_t>(target);
    return true;
  }

} // namespace pollen
