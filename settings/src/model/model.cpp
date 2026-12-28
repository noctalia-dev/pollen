#include "model/model.h"

#include "catalog/value_codec.h"
#include "pollen-desktop-ipc/control_center.h"
#include "pollen-desktop-ipc/fonts.h"

#include <algorithm>
#include <map>
#include <ranges>
#include <set>
#include <unordered_set>

namespace pollen {
  Model::Model() {
    m_bars.push_back(defaultSurface("default"));
    for (const auto& s : settings()) {
      if (s.storage == Storage::Local) {
        m_values.emplace(s.id, s.initial);
      }
    }
  }

  const Value& Model::get(const Setting& s) const {
    // The application picker reads associations from the system. They have no local override.
    if (s.storage == Storage::AppDefault) {
      return s.initial;
    }
    if (s.storage == Storage::Motion) {
      static const Value reduced = true, normal = false;
      return !std::get<bool>(get("shell.animation.enabled")) && !std::get<bool>(get("animation.enabled")) ? reduced
                                                                                                          : normal;
    }
    if (s.scalar()) {
      return state.find(s.id)->displayed;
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
    if (s.widget) {
      return widgetValue(s, false);
    }
    if (s.surface()) {
      return surfaceProfile().value(m_barScope, s.id);
    }
    return m_values.at(s.id);
  }

  const Value& Model::get(std::string_view id) const { return get(setting(id)); }

  std::string Model::fontFamily(const Setting& field) const {
    namespace fonts = desktop::ipc::fonts;
    const auto& value = std::get<std::string>(get(field));
    if (!value.empty()) {
      return value;
    }
    if (!field.inheritsFrom.empty()) {
      return fontFamily(setting(field.inheritsFrom));
    }
    return field.id == fonts::id(fonts::monospace) ? systemFonts.monospace : systemFonts.regular;
  }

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
    if (s.storage == Storage::Widget && s.widgetKey == "background") {
      // Only standalone placements use the widget's own background.
      return std::ranges::any_of(barSlots, [&](const auto& slot) {
        return std::ranges::contains(std::get<StringList>(get(slot.id)), m_selectedWidget);
      });
    }
    if (s.widget && s.widget->horizontalOnly) {
      const auto& position = std::get<std::string>(get("bar.position"));
      if (position == "Left" || position == "Right") {
        return false;
      }
    }
    if ((s.id == "widget.dock.magnification_scale" || s.id == "widget.dock.icon_shadow")
        && std::ranges::contains(widgetSettings(), "widget.dock.appearance", &Setting::id)
        && get("widget.dock.appearance") == Value{"auto"}) {
      const auto& bar = surfaceProfile();
      const auto& docks = bar.magnifiedDocks;
      const auto it = docks.find(bar.overrides.contains(m_barScope) ? m_barScope : "");
      return it != docks.end() && std::ranges::contains(it->second, m_selectedWidget);
    }
    if (s.widget) {
      const auto matches = [this](const WidgetCondition& c) {
        const auto& fields = widgetSettings();
        const auto field = std::ranges::find(fields, c.id, &Setting::id);
        if (field == fields.end()) {
          return false;
        }
        const auto& value = get(*field);
        if (const auto* list = std::get_if<StringList>(&value)) {
          return c.nonEmpty && !list->empty();
        }
        if (const auto* text = std::get_if<std::string>(&value)) {
          return c.nonEmpty ? !text->empty() : std::ranges::contains(c.values, *text);
        }
        if (const auto* flag = std::get_if<bool>(&value)) {
          return std::ranges::contains(c.values, *flag ? "true" : "false");
        }
        const auto number = std::get_if<int>(&value);
        return number && std::ranges::contains(c.values, std::to_string(*number));
      };
      return (s.widget->any.empty() || std::ranges::any_of(s.widget->any, matches))
          && std::ranges::all_of(s.widget->all, matches);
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
      for (const auto& s : settings()) {
        for (const auto* conditions : {&s.visibleWhen, &s.hiddenWhen, &s.enabledWhen}) {
          for (const auto& c : *conditions) {
            keys.insert(c.key);
          }
        }
      }
      return keys;
    }();
    return controllers.contains(id);
  }

  void Model::applyEffects(const Setting& s) {
    if (s.effects & Effect::KeybindModifier) {
      keybinds.setModifier(std::get<std::string>(get(s)));
    }
  }

  bool Model::supported(const Setting& s) const {
    if ((s.surface() || (s.storage == Storage::Widget && !m_barScope.empty())) && !editableScope()) {
      return false;
    }
    if (s.surface() || s.widget) {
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
    const auto* other = day ? "nightlight.temperature_night" : "nightlight.temperature_day";
    const int limit = day ? *kelvin - s.step : *kelvin + s.step;
    const int current = std::get<int>(get(other));
    if ((day ? current > limit : current < limit) && !state.set(other, limit)) {
      return false;
    }
    return state.set(s.id, value);
  }

  bool Model::isHomeColumn(std::string_view key) {
    return key == "control_center.home_left" || key == "control_center.home_right";
  }

  bool Model::canAddHomeControl(const HomeControl& control) const {
    return control.available
        && (control.id == desktop::ipc::control_center::kSpacer
            || (!std::ranges::contains(std::get<StringList>(get("control_center.home_left")), control.id)
                && !std::ranges::contains(std::get<StringList>(get("control_center.home_right")), control.id)));
  }

  bool Model::setHomeLayout(StringList left, StringList right) {
    const auto& l = setting("control_center.home_left");
    const auto& r = setting("control_center.home_right");
    if (!supported(l) || !supported(r) || std::ranges::any_of(left, [&](const auto& id) {
          return id != desktop::ipc::control_center::kSpacer && std::ranges::contains(right, id);
        })) {
      return false;
    }
    const Value nextLeft = std::move(left), nextRight = std::move(right);
    if (!configValue(l, nextLeft) || !configValue(r, nextRight)) {
      return false;
    }
    return (get(l) == nextLeft || state.set(l.id, nextLeft)) && (get(r) == nextRight || state.set(r.id, nextRight));
  }

  DisplayTarget Model::displayTarget(const Setting& follow) const {
    if (std::get<bool>(get(follow))) {
      return DisplayTarget::Active;
    }
    return std::get<StringList>(get(follow.displayList)).empty() ? DisplayTarget::All : DisplayTarget::Selected;
  }

  bool Model::setDisplayTarget(const Setting& follow, DisplayTarget target) {
    const auto& list = setting(follow.displayList);
    if (!supported(follow) || !supported(list)) {
      return false;
    }
    auto displays = std::get<StringList>(get(list));
    if (target == DisplayTarget::All) {
      displays.clear();
    } else if (target == DisplayTarget::Selected && displays.empty()) {
      // An empty list means every display, so start with all of them turned on.
      displays = outputNames();
      if (displays.empty()) {
        return false;
      }
    }
    const Value active = target == DisplayTarget::Active, next = std::move(displays);
    return (get(list) == next || state.set(list.id, next)) && (get(follow) == active || state.set(follow.id, active));
  }

  bool Model::setCommunityTemplate(const std::string& id, bool selected, std::string_view approval) {
    const auto& apps = setting("theme.templates.community_ids");
    const auto& reloads = setting("theme.templates.reload_approvals");
    const auto prefix = id + ":";
    if (!supported(apps) || !supported(reloads) || id.empty() || (!approval.empty() && !approval.starts_with(prefix))) {
      return false;
    }
    auto ids = std::get<StringList>(get(apps));
    auto tokens = std::get<StringList>(get(reloads));
    std::erase_if(tokens, [&](const auto& token) { return token.starts_with(prefix); });
    if (!selected) {
      std::erase(ids, id);
    } else {
      if (!std::ranges::contains(ids, id)) {
        ids.push_back(id);
      }
      if (!approval.empty()) {
        tokens.emplace_back(approval);
      }
    }
    return (std::get<StringList>(get(reloads)) == tokens || set(reloads, std::move(tokens)))
        && (std::get<StringList>(get(apps)) == ids || set(apps, std::move(ids)));
  }

  bool Model::set(const Setting& s, Value value) {
    if (s.storage == Storage::AppDefault) {
      return false;
    }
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
      if (s.id == "nightlight.temperature_day" || s.id == "nightlight.temperature_night") {
        return setTemperature(s, value);
      }
      if (!state.set(s.id, value)) {
        return false;
      }
      applyEffects(s);
      return true;
    }
    if (value.index() != s.initial.index() && !(s.rulePattern() && std::holds_alternative<StringList>(value))) {
      return false;
    }
    if ((s.control == Control::Choice || s.control == Control::Segmented)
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
        if ((s.source != ChoiceSource::Outputs && !std::ranges::contains(s.choices, item))
            || !seen.insert(item).second) {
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
    if (s.widget) {
      if (!supported(s)
          || (s.storage == Storage::Widget
              && (m_selectedWidget.empty() || s.widgetType != widgetType(m_selectedWidget)))) {
        return false;
      }
      if (s.widget->input != WidgetField::Input::Plain && !s.widget->accepts(std::get<std::string>(value))) {
        return false;
      }
      if (value == widgetValue(s, true)
          || ((s.control == Control::FontFamily || s.control == Control::Color)
              && std::get<std::string>(value).empty())) {
        resetWidgetField(s);
        return true;
      }
      auto& widget = editWidget(s);
      widget.values[s.id] = std::move(value);
      widget.fields[s.id] = BarEdit::Set;
      return true;
    }
    if (s.surface()) {
      auto& profile = m_bars.at(m_bar);
      const auto& scope = m_barScope;
      if (!supported(s)) {
        return false;
      }
      const auto* file = profile.fileValue(scope, s.id);
      const auto& baseline = file ? *file : scope.empty() ? s.initial : profile.base.at(s.id);
      if (value == baseline) {
        resetSurfaceField(s);
        return true;
      }
      profile.fields[scope][s.id] = BarEdit::Set;
      m_barsPending = true;
      if (scope.empty()) {
        profile.base[s.id] = std::move(value);
        // Displays can inherit a lane but own a replacement group array (desktop_store_test).
        if (profile.groups.size() > 1 && std::ranges::contains(barSlots, s.id, &BarSlot::id)) {
          for (const auto& token : std::get<StringList>(profile.base.at(s.id))) {
            if (const auto* group = this->group(token)) {
              for (auto& [monitor, local] : profile.groups) {
                if (!monitor.empty()
                    && !profile.overrides.at(monitor).contains(s.id)
                    && local.edit != BarEdit::Unsupported
                    && local.edit != BarEdit::Reset
                    && !std::ranges::contains(local.groups, token, &BarGroup::token)) {
                  local.groups.push_back(*group);
                  local.edit = BarEdit::Set;
                }
              }
            }
          }
        }
      } else {
        profile.overrides[scope][s.id] = std::move(value);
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
    if (s.surface() || s.widget) {
      const auto edit = barEdit(s);
      return edit == BarEdit::Saved || edit == BarEdit::Set;
    }
    if (s.storage == Storage::Output) {
      if (page(s.page).extra == PageExtra::DisplayMap) {
        return displayDirty();
      }
      return !m_workspaceOutputs.empty() && m_workspaceOutputs[m_workspaceOutput].contains(s.id);
    }
    return get(s) != s.initial;
  }

  void Model::resetField(const Setting& s) {
    if (s.scalar()) {
      state.reset(s.id);
      applyEffects(s);
    } else if (s.widget) {
      resetWidgetField(s);
    } else if (s.surface()) {
      resetSurfaceField(s);
    }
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
        selectDisplay(m_display);
      }
      return true;
    }
    if (target.extra == PageExtra::BarManager) {
      auto& profile = m_bars.at(m_bar);
      const auto& scope = m_barScope;
      if (auto it = profile.groups.find(scope);
          it != profile.groups.end() && (it->second.edit == BarEdit::Saved || it->second.edit == BarEdit::Set)) {
        it->second = {.edit = BarEdit::Reset};
        m_barsPending = true;
      }
      if (auto widgets = profile.widgets.find(scope); widgets != profile.widgets.end() && editableScope()) {
        for (auto& widget : widgets->second | std::views::values) {
          if (widget.canReset()) {
            widget.reset();
            m_barsPending = true;
          }
        }
      }
      if (auto space = profile.emptySpace.find(scope);
          space != profile.emptySpace.end() && editableScope() && space->second.canReset()) {
        space->second.reset();
        m_barsPending = true;
      }
      if (auto fields = profile.fields.find(scope); fields != profile.fields.end()) {
        for (const auto& [key, edit] : fields->second) {
          resetSurfaceField(setting(key));
        }
      }
      return true;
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
          resetField(s);
          continue;
        }
        if (s.storage == Storage::Motion) {
          if (supported(s) && std::get<bool>(get(s))) {
            state.reset("animation.enabled");
            state.reset("shell.animation.enabled");
          }
          continue;
        }
        set(s, s.initial);
      }
    }
    return true;
  }

  void Model::restoreOverrides(const SettingsState::Edits& overrides) {
    state.restore(overrides);
    for (const auto& [id, value] : overrides) {
      applyEffects(setting(id));
    }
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
    if (all([](const Page& p) { return p.extra == PageExtra::BarManager; })) {
      if (auto widgets = surfaceProfile().widgets.find(m_barScope);
          widgets != surfaceProfile().widgets.end() && editableScope()) {
        count +=
            static_cast<std::size_t>(std::ranges::count_if(widgets->second | std::views::values, &BarWidget::canReset));
      }
      if (const auto* space = scopedEmptySpace(); space && space->canReset() && editableScope()) {
        ++count;
      }
      const auto& scopes = surfaceProfile().groups;
      if (auto it = scopes.find(m_barScope);
          it != scopes.end() && (it->second.edit == BarEdit::Saved || it->second.edit == BarEdit::Set)) {
        ++count;
      }
    }
    return count;
  }
} // namespace pollen
