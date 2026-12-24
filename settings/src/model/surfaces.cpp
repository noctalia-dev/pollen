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

  namespace {
    bool moveItem(StringList& from, std::size_t index, StringList& into, std::size_t insertion) {
      if (index >= from.size() || insertion > into.size()) {
        return false;
      }
      if (&from == &into) {
        if (insertion > index) {
          --insertion;
        }
        const auto [low, high] = std::minmax(index, insertion);
        if (std::all_of(
                from.begin() + static_cast<std::ptrdiff_t>(low), from.begin() + static_cast<std::ptrdiff_t>(high + 1),
                [&](const auto& id) { return id == from[index]; }
            )) {
          return false;
        }
      }
      auto item = std::move(from[index]);
      from.erase(from.begin() + static_cast<std::ptrdiff_t>(index));
      into.insert(into.begin() + static_cast<std::ptrdiff_t>(insertion), std::move(item));
      return true;
    }
  } // namespace

  bool
  Model::moveHomeControl(std::string_view source, std::size_t index, std::string_view target, std::size_t insertion) {
    if (!isHomeColumn(source) || !isHomeColumn(target)) {
      return false;
    }
    constexpr auto leftKey = "control_center.home_left";
    auto left = std::get<StringList>(get(leftKey));
    auto right = std::get<StringList>(get("control_center.home_right"));
    return moveItem(source == leftKey ? left : right, index, target == leftKey ? left : right, insertion)
        && setHomeLayout(std::move(left), std::move(right));
  }

  bool Model::moveWidget(std::string_view source, std::size_t index, std::string_view target, std::size_t insertion) {
    auto valid = [](std::string_view id) { return std::ranges::contains(barSlots, id, &BarSlot::id); };
    if (!valid(source) || !valid(target)) {
      return false;
    }
    auto from = std::get<StringList>(get(source));
    if (source == target) {
      return moveItem(from, index, from, insertion) && set(setting(source), std::move(from));
    }
    auto into = std::get<StringList>(get(target));
    if (index >= from.size() || std::ranges::contains(into, from[index]) || !moveItem(from, index, into, insertion)) {
      return false;
    }
    set(setting(source), std::move(from));
    set(setting(target), std::move(into));
    return true;
  }

  const CapsuleScope& Model::capsules() const {
    const auto& scopes = surfaceProfile().capsules;
    if (auto it = scopes.find(m_barScope); it != scopes.end() && it->second.edit != BarEdit::Reset) {
      return it->second;
    }
    static const CapsuleScope empty;
    return scopes.contains("") ? scopes.at("") : empty;
  }

  const Capsule* Model::capsule(std::string_view token) const {
    if (!token.starts_with(desktop::ipc::kCapsuleGroupTokenPrefix)) {
      return nullptr;
    }
    const auto& groups = capsules().groups;
    const auto it = std::ranges::find(groups, token, &Capsule::token);
    return it == groups.end() ? nullptr : &*it;
  }

  std::vector<Capsule>& Model::editableCapsules() {
    auto& bar = m_bars[m_bar];
    if (!m_barScope.empty()) {
      bar.overrides.try_emplace(m_barScope);
    }
    // The wire format replaces the whole array, including inherited groups.
    const auto& inherited = capsules();
    auto& local = bar.capsules[m_barScope];
    if (&local != &inherited) {
      local.groups = inherited.groups;
    }
    local.edit = BarEdit::Set;
    m_barsPending = true;
    return local.groups;
  }

  Capsule* Model::editCapsule(std::string_view token) {
    if (!capsule(token) || !supported(setting(barSlots.front().id))) {
      return nullptr;
    }
    auto& groups = editableCapsules();
    return &*std::ranges::find(groups, token, &Capsule::token);
  }

  bool Model::groupWidgets(std::string_view lane, const std::set<std::size_t>& indices, std::string_view token) {
    if (!std::ranges::contains(barSlots, lane, &BarSlot::id)
        || !supported(setting(lane))
        || capsules().edit == BarEdit::Unsupported
        || indices.size() < (token.empty() ? 2U : 1U)) {
      return false;
    }
    const auto& items = std::get<StringList>(get(lane));
    if (*indices.rbegin() >= items.size()
        || (!token.empty() && (!capsule(token) || !std::ranges::contains(items, token)))) {
      return false;
    }
    Capsule group;
    for (auto i : indices) {
      if (items[i].starts_with(desktop::ipc::kCapsuleGroupTokenPrefix)) {
        return false;
      }
      group.members.push_back(items[i]);
    }
    if (token.empty()) {
      const auto& bar = surfaceProfile();
      for (unsigned n = 1;; ++n) {
        group.token = std::string(desktop::ipc::kCapsuleGroupTokenPrefix) + std::to_string(n);
        if (!barReferencesWidget(m_bars, group.token) && std::ranges::none_of(bar.capsules, [&](const auto& scope) {
              return std::ranges::contains(scope.second.groups, group.token, &Capsule::token);
            })) {
          break;
        }
      }
      group.towardStart = lane == "bar.end"
          || (lane == "bar.center" && *indices.begin() < items.size() - indices.size() - *indices.begin());
    }
    StringList next;
    for (std::size_t i = 0; i < items.size(); ++i) {
      if (!indices.contains(i)) {
        next.push_back(items[i]);
      } else if (token.empty() && i == *indices.begin()) {
        next.push_back(group.token);
      }
    }
    if (!token.empty()) {
      auto* target = editCapsule(token);
      if (!target) {
        return false;
      }
      target->members.append_range(group.members | std::views::as_rvalue);
    } else {
      editableCapsules().push_back(std::move(group));
    }
    return set(setting(lane), std::move(next));
  }

  bool Model::ungroup(std::string_view lane, std::size_t index, std::optional<std::size_t> member) {
    if (!std::ranges::contains(barSlots, lane, &BarSlot::id) || !supported(setting(lane))) {
      return false;
    }
    auto items = std::get<StringList>(get(lane));
    const auto* group = index < items.size() ? capsule(items[index]) : nullptr;
    if (!group || (member && *member >= group->members.size())) {
      return false;
    }
    auto pos = items.begin() + static_cast<std::ptrdiff_t>(index);
    if (member && group->members.size() > 1) {
      auto* target = editCapsule(items[index]);
      if (!target) {
        return false;
      }
      items.insert(pos + 1, std::move(target->members[*member]));
      target->members.erase(target->members.begin() + static_cast<std::ptrdiff_t>(*member));
    } else {
      const auto token = items[index];
      items.insert_range(items.erase(pos), group->members);
      if (!set(setting(lane), std::move(items))) {
        return false;
      }
      auto& bar = m_bars[m_bar];
      // A second placement or a display inheriting the group may still need it.
      const auto references = [&](const Values& values) {
        return std::ranges::any_of(barSlots, [&](const auto& slot) {
          auto it = values.find(slot.id);
          return it != values.end() && std::ranges::contains(std::get<StringList>(it->second), token);
        });
      };
      if (m_barScope.empty()) {
        if (references(bar.base) || std::ranges::any_of(bar.overrides, [&](const auto& scope) {
              return !bar.capsules.contains(scope.first) && references(scope.second);
            })) {
          return true;
        }
      } else if (!bar.capsules.contains(m_barScope) || std::ranges::any_of(barSlots, [&](const auto& slot) {
                   return std::ranges::contains(std::get<StringList>(get(slot.id)), token);
                 })) {
        return true;
      }
      auto& groups = editableCapsules();
      std::erase_if(groups, [&](const Capsule& entry) { return entry.token == token; });
      if (groups.empty()) {
        bar.capsules.at(m_barScope).edit = BarEdit::Reset;
      }
      return true;
    }
    return set(setting(lane), std::move(items));
  }

  std::string Model::widgetType(std::string_view name) const {
    if (name.starts_with(desktop::ipc::kCapsuleGroupTokenPrefix) || name.contains('.')) {
      return {};
    }
    auto it = m_barWidgets.find(name);
    return it != m_barWidgets.end() && !it->second.type.empty() ? it->second.type : std::string(name);
  }

  namespace {
    std::string barWidgetBase(std::string_view type) {
      // Plugin ids may contain dots, which separate keys in config paths.
      std::string base(type);
      std::ranges::replace(base, '.', '_');
      return base;
    }
  } // namespace

  std::optional<std::string_view> barWidgetSuffix(std::string_view name, std::string_view type) {
    if (type.empty() || !name.starts_with(barWidgetBase(type))) {
      return {};
    }
    name.remove_prefix(type.size());
    if (name.empty()) {
      return name;
    }
    if (!name.starts_with('_')) {
      return {};
    }
    name.remove_prefix(1);
    if (name.empty() || name.front() == '0' || name == "1" || name.find_first_not_of("0123456789") != name.npos) {
      return {};
    }
    return name;
  }

  bool barReferencesWidget(const std::vector<SurfaceProfile>& bars, std::string_view name) {
    for (const auto& bar : bars) {
      for (const auto& [_, scope] : bar.capsules) {
        if (std::ranges::any_of(scope.groups, [&](const auto& group) {
              return std::ranges::contains(group.members, name);
            })) {
          return true;
        }
      }
      for (const auto& slot : barSlots) {
        const auto contains = [&](const Values& values) {
          auto it = values.find(slot.id);
          return it != values.end() && std::ranges::contains(std::get<StringList>(it->second), name);
        };
        if (contains(bar.base) || std::ranges::any_of(bar.overrides | std::views::values, contains)) {
          return true;
        }
      }
    }
    return false;
  }

  std::string Model::addWidget(std::string type) {
    const auto base = barWidgetBase(type);
    std::string name = base;
    for (int i = 2; m_barWidgets.contains(name) || barReferencesWidget(m_bars, name); ++i) {
      name = base + "_" + std::to_string(i);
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

  void Model::loadBars(std::vector<SurfaceProfile> bars, BarWidgets widgets) {
    const auto selected = std::ranges::find(bars, surfaceProfile().name, &SurfaceProfile::name);
    const bool missing = selected == bars.end();
    m_bar = missing ? 0 : static_cast<std::size_t>(selected - bars.begin());
    m_bars = std::move(bars);
    m_barWidgets = std::move(widgets);
    m_barsPending = false;
    if (missing || !canSelectMonitorScope(m_barScope)) {
      m_barScope.clear();
    }
    if (!m_selectedWidget.empty() && std::ranges::none_of(barSlots, [this](const BarSlot& slot) {
          return std::ranges::any_of(std::get<StringList>(get(slot.id)), [this](const auto& item) {
            const auto* group = capsule(item);
            return item == m_selectedWidget || (group && std::ranges::contains(group->members, m_selectedWidget));
          });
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
    const auto& bar = surfaceProfile();
    const auto it = bar.fields.find(m_barScope);
    return it == bar.fields.end() ? std::nullopt : find(it->second);
  }

  SurfaceProfile Model::defaultSurface(std::string name) {
    SurfaceProfile p{.name = std::move(name), .base = {}, .overrides = {}};
    for (const auto& s : settings()) {
      if (s.surface()) {
        p.base.emplace(s.id, s.initial);
      }
    }
    return p;
  }

  bool Model::canSelectMonitorScope(const std::string& scope) const {
    const auto& bar = surfaceProfile();
    if (scope.empty() || bar.overrides.contains(scope)) {
      return true;
    }
    // A new match uses the connector as its table key. A file may already use that key for another display.
    return !scope.contains('.')
        && !bar.name.contains('.')
        && std::ranges::contains(m_monitors, scope, &Monitor::name)
        && !std::ranges::contains(bar.monitorKeys | std::views::values, scope);
  }

  void Model::selectMonitorScope(std::string scope) {
    if (canSelectMonitorScope(scope)) {
      m_barScope = std::move(scope);
    }
  }

  void Model::removeMonitorOverride() {
    auto& profile = m_bars.at(m_bar);
    const auto& scope = m_barScope;
    if (scope.empty()
        || profile.fileMonitors.contains(scope)
        || profile.name.contains('.')
        || !profile.overrides.erase(scope)) {
      return;
    }
    profile.fields.erase(scope);
    profile.capsules.erase(scope);
    m_barsPending = true;
    m_barScope.clear();
  }

  bool Model::inherited(const Setting& s) const {
    const auto& overrides = surfaceProfile().overrides;
    const auto it = overrides.find(m_barScope);
    return s.surface() && !m_barScope.empty() && (it == overrides.end() || !it->second.contains(s.id));
  }

  bool Model::canResetInherited(const Setting& s) const { return supported(s) && changed(s); }

  void Model::resetInherited(const Setting& s) {
    const auto& scope = m_barScope;
    if (!scope.empty() && canResetInherited(s)) {
      auto& profile = m_bars.at(m_bar);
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
    m_bars.push_back(defaultSurface(std::move(name)));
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
