#include "model/model.h"
#include "pollen-desktop-ipc/bar.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <ranges>

namespace pollen {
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

  const Value* SurfaceProfile::fileValue(const std::string& scope, const std::string& id) const {
    if (auto it = fileValues.find(scope); it != fileValues.end()) {
      if (auto entry = it->second.find(id); entry != it->second.end()) {
        return &entry->second;
      }
    }
    return nullptr;
  }

  const Value& SurfaceProfile::value(const std::string& scope, const std::string& id) const {
    if (auto it = overrides.find(scope); it != overrides.end()) {
      if (auto entry = it->second.find(id); entry != it->second.end()) {
        return entry->second;
      }
    }
    return base.at(id);
  }

  const BarGroupScope& Model::groups() const { return surfaceProfile().groupsAt(m_barScope); }

  const BarGroupScope& SurfaceProfile::groupsAt(const std::string& scope) const {
    const auto& scopes = groups;
    if (auto it = scopes.find(scope); it != scopes.end() && it->second.edit != BarEdit::Reset) {
      return it->second;
    }
    static const BarGroupScope empty;
    return scopes.contains("") ? scopes.at("") : empty;
  }

  const BarGroup* Model::group(std::string_view token) const {
    if (!token.starts_with(desktop::ipc::kGroupTokenPrefix)) {
      return nullptr;
    }
    const auto& groups = this->groups().groups;
    const auto it = std::ranges::find(groups, token, &BarGroup::token);
    return it == groups.end() ? nullptr : &*it;
  }

  std::vector<BarGroup>& Model::editableGroups() {
    auto& bar = m_bars[m_bar];
    if (!m_barScope.empty()) {
      bar.overrides.try_emplace(m_barScope);
    }
    // The wire format replaces the whole array, including inherited groups.
    const auto& inherited = groups();
    auto& local = bar.groups[m_barScope];
    if (&local != &inherited) {
      local.groups = inherited.groups;
    }
    local.edit = BarEdit::Set;
    m_barsPending = true;
    return local.groups;
  }

  BarGroup* Model::editGroup(std::string_view token) {
    if (!group(token) || !supported(setting(barSlots.front().id))) {
      return nullptr;
    }
    auto& groups = editableGroups();
    return &*std::ranges::find(groups, token, &BarGroup::token);
  }

  bool Model::groupWidgets(std::string_view lane, const std::set<std::size_t>& indices, std::string_view token) {
    if (!std::ranges::contains(barSlots, lane, &BarSlot::id)
        || !supported(setting(lane))
        || groups().edit == BarEdit::Unsupported
        || indices.empty()) {
      return false;
    }
    const auto& items = std::get<StringList>(get(lane));
    if (*indices.rbegin() >= items.size()
        || (!token.empty() && (!group(token) || !std::ranges::contains(items, token)))) {
      return false;
    }
    BarGroup group;
    for (auto i : indices) {
      if (items[i].starts_with(desktop::ipc::kGroupTokenPrefix)) {
        return false;
      }
      group.members.push_back(items[i]);
    }
    if (token.empty()) {
      const auto& bar = surfaceProfile();
      for (unsigned n = 1;; ++n) {
        group.token = std::string(desktop::ipc::kGroupTokenPrefix) + std::to_string(n);
        if (!barReferencesWidget(m_bars, group.token) && std::ranges::none_of(bar.groups, [&](const auto& scope) {
              return std::ranges::contains(scope.second.groups, group.token, &BarGroup::token);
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
      auto* target = editGroup(token);
      if (!target) {
        return false;
      }
      std::ranges::move(group.members, std::back_inserter(target->members));
    } else {
      editableGroups().push_back(std::move(group));
    }
    return set(setting(lane), std::move(next));
  }

  bool Model::ungroup(std::string_view lane, std::size_t index, std::optional<std::size_t> member) {
    if (!std::ranges::contains(barSlots, lane, &BarSlot::id) || !supported(setting(lane))) {
      return false;
    }
    auto items = std::get<StringList>(get(lane));
    const auto* group = index < items.size() ? this->group(items[index]) : nullptr;
    if (!group || (member && *member >= group->members.size())) {
      return false;
    }
    auto pos = items.begin() + static_cast<std::ptrdiff_t>(index);
    if (member && group->members.size() > 1) {
      auto* target = editGroup(items[index]);
      if (!target) {
        return false;
      }
      items.insert(pos + 1, std::move(target->members[*member]));
      target->members.erase(target->members.begin() + static_cast<std::ptrdiff_t>(*member));
    } else {
      const auto token = items[index];
      items.insert(items.erase(pos), group->members.begin(), group->members.end());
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
              return !bar.groups.contains(scope.first) && references(scope.second);
            })) {
          return true;
        }
      } else if (!bar.groups.contains(m_barScope) || std::ranges::any_of(barSlots, [&](const auto& slot) {
                   return std::ranges::contains(std::get<StringList>(get(slot.id)), token);
                 })) {
        return true;
      }
      auto& groups = editableGroups();
      std::erase_if(groups, [&](const BarGroup& entry) { return entry.token == token; });
      if (groups.empty()) {
        bar.groups.at(m_barScope).edit = BarEdit::Reset;
      }
      return true;
    }
    return set(setting(lane), std::move(items));
  }

  std::string Model::widgetType(std::string_view name) const {
    if (name.starts_with(desktop::ipc::kGroupTokenPrefix) || name.contains('.')) {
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
      for (const auto& [_, scope] : bar.groups) {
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

  std::string Model::addWidget(std::string type, std::string choice) {
    const auto base = barWidgetBase(type);
    std::string name = base;
    for (int i = 2; m_barWidgets.contains(name) || barReferencesWidget(m_bars, name); ++i) {
      name = base + "_" + std::to_string(i);
    }
    BarWidget widget{.type = std::move(type), .added = true};
    if (!choice.empty()) {
      const auto& id = std::ranges::find(widgetTypes, widget.type, &WidgetType::type)->detailId;
      if (choice != std::get<std::string>(setting(id).initial)) {
        widget.fields[id] = BarEdit::Set;
        widget.values.emplace(id, std::move(choice));
      }
    }
    m_barWidgets.emplace(name, std::move(widget));
    m_barsPending = true;
    return name;
  }

  const BarWidget* Model::scopedWidget(std::string_view name) const {
    const auto* widgets = &m_barWidgets;
    if (!m_barScope.empty()) {
      const auto& scopes = surfaceProfile().widgets;
      auto it = scopes.find(m_barScope);
      if (it == scopes.end()) {
        return nullptr;
      }
      widgets = &it->second;
    }
    auto it = widgets->find(name);
    return it == widgets->end() ? nullptr : &it->second;
  }

  BarWidget& Model::editWidget() {
    m_barsPending = true;
    if (m_barScope.empty()) {
      return m_barWidgets[m_selectedWidget];
    }
    auto& bar = m_bars[m_bar];
    bar.overrides.try_emplace(m_barScope);
    return bar.widgets[m_barScope][m_selectedWidget];
  }

  BarWidget& Model::editWidget(const Setting& field) {
    if (field.storage == Storage::Plugin) {
      m_barsPending = true;
      return m_pluginSettings.at(field.widgetType);
    }
    return editWidget();
  }

  const Value* Model::widgetOverride(std::string_view name, const std::string& id, bool underlying) const {
    if (auto* widget = scopedWidget(name)) {
      const auto& values = underlying ? widget->fileValues : widget->values;
      if (auto it = values.find(id); it != values.end()) {
        return &it->second;
      }
    }
    if (!m_barScope.empty()) {
      if (auto shared = m_barWidgets.find(name); shared != m_barWidgets.end()) {
        const auto& values = shared->second.values;
        if (auto it = values.find(id); it != values.end()) {
          return &it->second;
        }
      }
    }
    return nullptr;
  }

  const Value& Model::widgetValue(const Setting& field, bool underlying) const {
    if (field.storage == Storage::Plugin) {
      if (auto it = m_pluginSettings.find(field.widgetType); it != m_pluginSettings.end()) {
        const auto& values = underlying ? it->second.fileValues : it->second.values;
        if (auto value = values.find(field.id); value != values.end()) {
          return value->second;
        }
      }
      return field.initial;
    }
    if (auto* value = widgetOverride(m_selectedWidget, field.id, underlying)) {
      return *value;
    }
    return field.inheritsFrom.empty() ? field.initial : get(field.inheritsFrom);
  }

  bool Model::widgetEnabled(std::string_view name) const {
    auto* enabled = widgetOverride(name, "widget." + widgetType(name) + ".enabled", false);
    return !enabled || *enabled != Value{false};
  }

  const BarWidget* Model::scopedEmptySpace() const {
    const auto& layers = surfaceProfile().emptySpace;
    const auto it = layers.find(m_barScope);
    return it == layers.end() ? nullptr : &it->second;
  }

  MouseBinding Model::mouseBinding(std::string_view gesture, ActionTarget target) const {
    const bool emptySpace = target == ActionTarget::EmptySpace;
    MouseBinding binding;
    const auto apply = [&](const MouseActions& actions) {
      if (auto it = actions.find(gesture); it != actions.end()) {
        binding.inherited = it->second;
      }
    };
    if (auto it = widgetActions.types.find(emptySpace ? desktop::ipc::kEmptySpace : widgetType(m_selectedWidget));
        it != widgetActions.types.end()) {
      if (std::ranges::contains(it->second.reserved, gesture)) {
        return {.reserved = true};
      }
      apply(it->second.defaults);
    }
    const auto& bar = surfaceProfile();
    const auto applyLayers = [&](const BarWidget* shared, const BarWidget* scoped) {
      if (shared && !m_barScope.empty()) {
        apply(shared->fileActions);
        apply(shared->actions);
      }
      if (scoped) {
        apply(scoped->fileActions);
        if (auto custom = scoped->actions.find(gesture); custom != scoped->actions.end()) {
          binding.custom = custom->second;
        }
      }
    };
    if (emptySpace) {
      const auto shared = bar.emptySpace.find("");
      applyLayers(shared == bar.emptySpace.end() ? nullptr : &shared->second, scopedEmptySpace());
      return binding;
    }
    const auto* defaults = &widgetActions.instances;
    if (auto scopes = widgetActions.monitors.find(bar.sourceName.empty() ? bar.name : bar.sourceName);
        scopes != widgetActions.monitors.end()) {
      if (auto it = scopes->second.find(m_barScope);
          it != scopes->second.end() && it->second.contains(m_selectedWidget)) {
        defaults = &it->second;
      }
    }
    if (auto it = defaults->find(m_selectedWidget); it != defaults->end()) {
      apply(it->second);
    }
    apply(bar.actions);
    const auto shared = m_barWidgets.find(m_selectedWidget);
    applyLayers(shared == m_barWidgets.end() ? nullptr : &shared->second, scopedWidget(m_selectedWidget));
    return binding;
  }

  bool Model::setMouseAction(const std::string& gesture, std::string action, ActionTarget target) {
    const bool emptySpace = target == ActionTarget::EmptySpace;
    if ((!emptySpace && m_selectedWidget.empty()) || !std::ranges::contains(widgetActions.gestures, gesture)) {
      return false;
    }
    const auto binding = mouseBinding(gesture, target);
    if (binding.inherited == action) {
      action.clear();
    }
    if (binding.reserved || binding.custom == action || (!m_barScope.empty() && !editableScope())) {
      return false;
    }
    if (emptySpace) {
      m_barsPending = true;
      if (!m_barScope.empty()) {
        m_bars[m_bar].overrides.try_emplace(m_barScope);
      }
    }
    auto& widget = emptySpace ? m_bars[m_bar].emptySpace[m_barScope] : editWidget();
    if (action.empty()) {
      widget.actions.erase(gesture);
    } else {
      widget.actions.insert_or_assign(gesture, std::move(action));
    }
    widget.actionEdits.insert(gesture);
    return true;
  }

  bool BarWidget::canReset() const {
    return !actions.empty() || std::ranges::any_of(fields | std::views::values, [](auto edit) {
      return edit == BarEdit::Saved || edit == BarEdit::Set;
    });
  }

  void BarWidget::resetField(const std::string& id) {
    fields.at(id) = BarEdit::Reset;
    if (auto it = fileValues.find(id); it != fileValues.end()) {
      values[id] = it->second;
    } else {
      values.erase(id);
    }
  }

  void BarWidget::reset() {
    for (const auto& [id, edit] : fields) {
      if (edit == BarEdit::Saved || edit == BarEdit::Set) {
        resetField(id);
      }
    }
    std::ranges::copy(actions | std::views::keys, std::inserter(actionEdits, actionEdits.end()));
    actions.clear();
  }

  void Model::resetWidgetField(const Setting& field) {
    if (field.widget && supported(field) && changed(field)) {
      editWidget(field).resetField(field.id);
    }
  }

  bool Model::canResetWidget() const {
    auto* widget = scopedWidget(m_selectedWidget);
    return widget && (m_barScope.empty() || editableScope()) && widget->canReset();
  }

  void Model::resetWidget() {
    if (canResetWidget()) {
      editWidget().reset();
    }
  }

  bool Model::canSelectWidgetScope(const std::string& scope) const {
    return canSelectMonitorScope(scope) && !widgetLane(m_selectedWidget, scope).empty();
  }

  std::string_view Model::widgetLane(std::string_view name, const std::string& scope) const {
    const auto& bar = surfaceProfile();
    const auto& groups = bar.groupsAt(scope).groups;
    for (const auto& slot : barSlots) {
      for (const auto& item : std::get<StringList>(bar.value(scope, setting(slot.id).id))) {
        if (item == name || std::ranges::any_of(groups, [&](const BarGroup& group) {
              return group.token == item && std::ranges::contains(group.members, name);
            })) {
          return slot.id;
        }
      }
    }
    return {};
  }

  std::string_view Model::selectWidgetLayout(std::string_view bar, std::string_view name, const std::string& monitor) {
    const auto target = std::ranges::find(m_bars, bar, &SurfaceProfile::name);
    if (target == m_bars.end() || widgetType(name).empty()) {
      return {};
    }
    selectBar(static_cast<std::size_t>(target - m_bars.begin()));
    if (!monitor.empty()) {
      if (!canSelectMonitorScope(monitor)) {
        return {};
      }
      selectMonitorScope(monitor);
      return widgetLane(name, monitor);
    }
    // Explicit IPC requests have no output. Prefer the base layout, then monitor-only placements.
    if (auto lane = widgetLane(name, {}); !lane.empty()) {
      return lane;
    }
    for (const auto& [scope, _] : target->overrides) {
      if (auto lane = widgetLane(name, scope); !lane.empty()) {
        selectMonitorScope(scope);
        return lane;
      }
    }
    selectMonitorScope({});
    return {};
  }

  void Model::loadBars(std::vector<SurfaceProfile> bars, BarWidgets widgets, BarWidgets plugins) {
    const auto selected = std::ranges::find(bars, surfaceProfile().name, &SurfaceProfile::name);
    const bool missing = selected == bars.end();
    m_bar = missing ? 0 : static_cast<std::size_t>(selected - bars.begin());
    m_bars = std::move(bars);
    m_barWidgets = std::move(widgets);
    m_pluginSettings = std::move(plugins);
    m_barsPending = false;
    if (missing || !canSelectMonitorScope(m_barScope)) {
      m_barScope.clear();
    }
    if (!m_selectedWidget.empty() && widgetLane(m_selectedWidget, m_barScope).empty()) {
      m_selectedWidget.clear();
    }
  }

  std::optional<BarEdit> Model::barEdit(const Setting& field) const {
    const auto find = [&](const BarFields& fields) -> std::optional<BarEdit> {
      auto it = fields.find(field.id);
      return it == fields.end() ? std::nullopt : std::optional(it->second);
    };
    if (field.storage == Storage::Plugin) {
      auto it = m_pluginSettings.find(field.widgetType);
      // A plugin disabled while its settings are open has nothing to edit.
      return it == m_pluginSettings.end() ? BarEdit::Unsupported : find(it->second.fields);
    }
    if (field.storage == Storage::Widget) {
      auto* widget = scopedWidget(m_selectedWidget);
      return widget ? find(widget->fields) : std::nullopt;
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

  bool Model::editableScope() const {
    const auto& bar = surfaceProfile();
    const auto key = bar.monitorKeys.find(m_barScope);
    return !bar.name.contains('.') && (key == bar.monitorKeys.end() || !key->second.contains('.'));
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
    profile.groups.erase(scope);
    profile.widgets.erase(scope);
    profile.emptySpace.erase(scope);
    m_barsPending = true;
    m_barScope.clear();
  }

  bool Model::inherited(const Setting& s) const {
    if (s.storage == Storage::Widget && !m_barScope.empty()) {
      auto* widget = scopedWidget(m_selectedWidget);
      return !widget || !widget->values.contains(s.id);
    }
    const auto& overrides = surfaceProfile().overrides;
    const auto it = overrides.find(m_barScope);
    return s.surface() && !m_barScope.empty() && (it == overrides.end() || !it->second.contains(s.id));
  }

  void Model::resetSurfaceField(const Setting& s) {
    if (!supported(s) || !changed(s)) {
      return;
    }
    auto& bar = m_bars[m_bar];
    auto& values = m_barScope.empty() ? bar.base : bar.overrides.at(m_barScope);
    if (auto* file = bar.fileValue(m_barScope, s.id)) {
      values[s.id] = *file;
    } else if (m_barScope.empty()) {
      values[s.id] = s.initial;
    } else {
      values.erase(s.id);
    }
    bar.fields.at(m_barScope).at(s.id) = BarEdit::Reset;
    m_barsPending = true;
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
