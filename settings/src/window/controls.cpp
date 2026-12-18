#include "controls/ui_parts.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "render/text/system_font.h"
#include "ui/controls/collapsible.h"
#include "ui/controls/input.h"
#include "ui/controls/select.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "window/settings_window.h"

#include <algorithm>
#include <charconv>
#include <ranges>

namespace pollen {
  using namespace parts;
  using parts::text;

  namespace {
    struct SettingGroup {
      std::string id, title;
      std::vector<const Setting*> rows;
      const Setting* toggle = nullptr;
    };

    std::vector<SettingGroup>
    settingGroups(const std::vector<const Setting*>& fields, const SettingsRegistry& registry) {
      std::vector<SettingGroup> groups;
      for (const auto* field : fields) {
        auto group = std::ranges::find(groups, field->group, &SettingGroup::id);
        if (group == groups.end()) {
          groups.push_back({field->group, i18n::tr("settings.navigation.groups." + field->group), {field}});
        } else {
          group->rows.push_back(field);
        }
      }
      if (groups.size() < 2 || fields.front()->page != "animations") {
        return groups;
      }
      std::ranges::sort(groups, {}, &SettingGroup::title);
      for (auto& group : groups) {
        auto toggle = std::ranges::find_if(group.rows, [](const Setting* field) {
          return field->id.ends_with(".enabled") || field->id == "animation.windows_drag.physics";
        });
        if (group.rows.size() > 1 && toggle != group.rows.end() && registry.find((*toggle)->id)->supported) {
          group.toggle = *toggle;
          group.rows.erase(toggle);
        }
      }
      return groups;
    }

    int parseLengthValue(std::string_view spec) {
      int n = 0;
      const auto digits = spec.ends_with('%') ? spec.substr(0, spec.size() - 1) : spec;
      std::from_chars(digits.data(), digits.data() + digits.size(), n);
      return n;
    }

    bool affectsControlState(const Setting& s) {
      return s.page == "panels"
          || s.page == "dock"
          || s.page == "displays"
          || s.id == "lockscreen.enabled"
          || s.id == "lockscreen_widgets.enabled"
          || s.id == "layout.stacking.drop_zones"
          || s.id == "input.touchpad.enabled"
          || s.id.starts_with("hot_corners.")
          || s.id == "idle.behavior.lock-and-suspend.enabled"
          || s.id == "backdrop.enabled"
          || s.id == "shell.settings_expand_all_groups"
          || s.id == "shell.circular_avatar"
          || s.id == "wallpaper.automation.enabled"
          || s.id == "input.focus.hover_raises"
          || s.id == "idle.behavior.lock.enabled"
          || s.id == "idle.behavior.screen-off.enabled"
          || s.id == "nightlight.enabled"
          || s.id == "network.wifi"
          || s.id == "audio.enable_sounds"
          || s.id == "system.monitor.enabled"
          || s.id == "widget.common.capsule"
          || s.id == "shell.session.grid"
          || s.id == "shell.clipboard_enabled"
          || s.id == "layout.mode"
          || s.id == "output.workspaces"
          || s.id == "input.focus.follows_mouse";
    }
  } // namespace

  void SettingsWindow::addSections(Flex& content, const std::vector<const Setting*>& fields) {
    auto groups = settingGroups(fields, m_model.registry);
    if (groups.empty()) {
      return;
    }
    auto stack = column(0);
    stack->setFill(colorSpecFromRole(ColorRole::SurfaceContainerLow));
    stack->setStyleRadius(10);
    stack->setPadding(4);
    if (groups.size() == 1) {
      addSettingRows(*stack, fields);
      content.addChild(std::move(stack));
      return;
    }

    const bool expandAll = enabled(m_model, "shell.settings_expand_all_groups");
    if (m_expandAllGroups != expandAll) {
      m_expandedGroups.clear();
      m_expandAllGroups = expandAll;
    }
    const auto key = m_widgetEditor.empty() ? m_location.page : "widget." + m_widgetEditor;
    auto [it, fresh] = m_expandedGroups.try_emplace(key);
    auto& expanded = it->second;
    for (auto& group : groups) {
      const bool first = &group == &groups.front();
      if (!first) {
        stack->addChild(dividerLine(1));
      }
      auto section = std::make_unique<Collapsible>();
      section->setHeaderPadding(0, 12);
      section->headerInput()->setTabFocusKey("section-" + group.id);
      auto heading = row(12);
      heading->setMinHeight(44);
      auto title = text(group.title, Style::fontSizeTitle, ColorRole::Secondary, FontWeight::Bold, 0);
      title->setFlexGrow(1);
      heading->addChild(std::move(title));
      if (group.toggle) {
        heading->addChild(control(*group.toggle, nullptr));
        if (group.toggle->id == m_highlight) {
          heading->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
          m_highlightNode = heading.get();
        }
      }
      section->setHeader(std::move(heading));
      const bool highlightRow = std::ranges::contains(group.rows, m_highlight, &Setting::id);
      if ((fresh && (expandAll || first)) || highlightRow) {
        expanded.insert(group.id);
      }
      auto body = column(0);
      auto update = [this, rows = body.get(), fields = std::move(group.rows)](bool open) {
        // Build expensive controls such as font lists only on first expansion.
        if (open && rows->children().empty()) {
          addSettingRows(*rows, fields);
        }
      };
      section->setBody(std::move(body));
      section->setExpandedImmediate(expanded.contains(group.id));
      update(section->expanded());
      section->setOnToggle([this, key, id = group.id, update = std::move(update), highlightRow](bool open) {
        if (open) {
          m_expandedGroups[key].insert(id);
        } else {
          m_expandedGroups[key].erase(id);
          if (highlightRow) {
            m_highlight.clear();
          }
        }
        update(open);
      });
      stack->addChild(std::move(section));
    }
    content.addChild(std::move(stack));
  }

  void SettingsWindow::addSettingRows(Flex& rows, const std::vector<const Setting*>& fields) {
    if (fields.front()->page == "panels" && fields.front()->group == "widget-sections") {
      addWidgetSections(rows);
      return;
    }
    if (fields.size() == 2
        && fields.front()->id.ends_with("_activity_threshold")
        && fields.back()->id.ends_with("_critical_threshold")) {
      rows.addChild(settingRow(*fields.front(), fields.back()));
      return;
    }
    for (const auto* field : fields) {
      if (field != fields.front()) {
        rows.addChild(dividerLine(1));
      }
      rows.addChild(settingRow(*field));
    }
  }

  std::unique_ptr<Node> SettingsWindow::settingRow(const Setting& s, const Setting* upper) {
    if (s.globalOverride() && !m_model.registry.find(s.id)->supported) {
      auto line = row(10);
      line->setPadding(12);
      line->addChild(copyBlock(s.title(), i18n::tr("settings.controls.unsupported"), 14));
      return line;
    }
    if (s.control == Control::List || s.control == Control::MultiSelect) {
      auto block = column(10);
      block->setPadding(12);
      block->addChild(copyBlock(s.title(), s.description(), 14));
      if (s.id.contains("[].layout.")) {
        const auto& group = m_model.collections.at(s.page);
        if (!group.entries.empty() && group.entries.at(group.selected).fields.contains(s.id)) {
          block->addChild(button(
              i18n::tr("settings.controls.inherit"), "refresh",
              [this, &s] {
                auto& current = m_model.collections.at(s.page);
                current.entries.at(current.selected).resetField(s.id);
                commitSetting(s);
              },
              ButtonVariant::Ghost, 28
          ));
        } else {
          block->addChild(text(i18n::tr("settings.controls.inherited"), 13, ColorRole::OnSurfaceVariant));
        }
      }
      if (!controlEnabled(s)) {
        block->addChild(text(i18n::tr("settings.controls.unused"), 13, ColorRole::OnSurfaceVariant));
      } else if (s.control == Control::List) {
        addListEditor(*block, s);
      } else {
        block->addChild(control(s, nullptr));
      }
      if (m_highlight == s.id) {
        m_highlightNode = block.get();
      }
      return block;
    }
    auto line = m_contentWidth < 650 ? column(10) : row(16);
    line->setPadding(12, 12);
    line->setMinHeight(64);
    auto copy = upper
        ? copyBlock(i18n::tr("settings.controls.thresholds"), i18n::tr("settings.controls.thresholds-hint"), 14)
        : copyBlock(s.title(), s.description(), 14);
    if (m_contentWidth < 650) {
      copy->setFlexGrow(0);
    }
    if ((s.page == "panels" || s.page == "dock") && !m_model.monitorScope(s.page == "dock").empty()) {
      auto status = row(6);
      status->addChild(icon(m_model.inherited(s) ? "link" : "edit", 13, ColorRole::OnSurfaceVariant));
      status->addChild(text(
          m_model.inherited(s) ? i18n::tr("settings.controls.inherited") : i18n::tr("settings.controls.overridden"), 12,
          ColorRole::OnSurfaceVariant
      ));
      if (!m_model.inherited(s)) {
        status->addChild(button(
            i18n::tr("settings.controls.inherit"), "refresh",
            [this, &s] {
              m_model.resetInherited(s);
              requestBody(true);
            },
            ButtonVariant::Ghost, 24
        ));
      }
      copy->addChild(std::move(status));
    }
    if (s.id == "general.mod_key") {
      const auto count = m_model.bindings.overlaps(std::get<std::string>(m_model.get(s))).size();
      if (count) {
        copy->addChild(text(
            i18n::trp("settings.bindings.overlap-count", static_cast<long>(count)), 13, ColorRole::Primary,
            FontWeight::Medium, 0
        ));
      }
    }
    line->addChild(std::move(copy));
    if (m_highlight == s.id || (upper && m_highlight == upper->id)) {
      line->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
      line->setBorder(colorSpecFromRole(ColorRole::Primary), 1);
      line->setRadius(9);
      m_highlightNode = line.get();
    }
    const bool desktop = s.id == "desktop_widgets.enabled";
    const bool lock =
        s.id == "lockscreen_widgets.enabled" && enabled(m_model, "lockscreen.enabled") && enabled(m_model, s.id);
    if (desktop || lock || m_contentWidth < 650) {
      auto controls = row(10);
      controls->setJustify(FlexJustify::End);
      if (desktop || lock) {
        controls->addChild(button(
            i18n::tr("settings.controls.edit-widgets"), "external-link",
            [this, desktop] {
              feedback(
                  desktop ? i18n::tr("settings.controls.desktop-widgets-unavailable")
                          : i18n::tr("settings.controls.lock-widgets-unavailable"),
                  Notice::Warning
              );
            },
            ButtonVariant::Outline
        ));
      }
      controls->addChild(control(s, upper));
      line->addChild(std::move(controls));
    } else {
      line->addChild(control(s, upper));
    }
    return line;
  }

  bool SettingsWindow::controlEnabled(const Setting& s) const {
    if (s.usesUmbriel() && !m_umbriel.writable()) {
      return false;
    }
    if (m_model.editingRule(s)) {
      return true;
    }
    if (s.id.starts_with("output.") && m_model.monitors().empty()) {
      return false;
    }
    if ((s.id == "output.mode" || s.id == "output.refresh") && m_model.displayChoices(s).empty()) {
      return false;
    }
    if (s.id.starts_with("layout.stacking.drop_zone_actions.")) {
      return enabled(m_model, "layout.stacking.drop_zones");
    }
    if (s.id.starts_with("hot_corners.") && !s.id.ends_with(".enabled")) {
      return enabled(m_model, s.id.substr(0, s.id.rfind('.')) + ".enabled");
    }
    if (s.id.starts_with("input.touchpad.") && s.page == "touchpad" && s.id != "input.touchpad.enabled") {
      return enabled(m_model, "input.touchpad.enabled");
    }
    if (s.id == "idle.behavior.lock-and-suspend.timeout") {
      return enabled(m_model, "idle.behavior.lock-and-suspend.enabled");
    }
    if (s.id == "backdrop.blur_intensity" || s.id == "backdrop.tint_intensity") {
      return enabled(m_model, "backdrop.enabled");
    }
    if (s.id == "audio.sound_theme"
        || s.id == "audio.sound_volume"
        || (s.id.starts_with("audio.enable_") && s.id.ends_with("_sounds") && s.id != "audio.enable_sounds")) {
      return enabled(m_model, "audio.enable_sounds");
    }
    if (s.id.starts_with("system.monitor.") && s.id != "system.monitor.enabled") {
      return enabled(m_model, "system.monitor.enabled");
    }
    if (s.id.starts_with("widget.common.capsule_")) {
      return enabled(m_model, "widget.common.capsule");
    }
    if (s.id == "shell.session.grid_columns") {
      return enabled(m_model, "shell.session.grid");
    }
    if (s.id == "shell.clipboard_auto_paste") {
      return enabled(m_model, "shell.clipboard_enabled");
    }
    if (s.page == "displays" && m_model.displayPreviewing()) {
      return false;
    }
    if (s.page == "displays" && s.id != "output.enabled" && !enabled(m_model, "output.enabled")) {
      return false;
    }
    if (s.id == "bar.auto_hide_delay_ms") {
      return selected(m_model, "bar.auto_hide_mode") == "On";
    }
    if (s.id == "bar.show_on_workspace_switch" || s.id == "bar.auto_hide_reserve_space") {
      return selected(m_model, "bar.auto_hide_mode") != "Off";
    }
    if (s.id == "dock.auto_hide_reveal_delay_ms") {
      return selected(m_model, "dock.auto_hide_mode") != "Off";
    }
    if (s.id.starts_with("bar.capsule_")) {
      return enabled(m_model, "bar.capsule");
    }
    if (s.id == "dock.magnification_scale") {
      return enabled(m_model, "dock.magnification");
    }
    if (s.id.starts_with("dock.launcher_") && s.id != "dock.launcher_position") {
      return selected(m_model, "dock.launcher_position") != "None";
    }
    if (s.id == "output.workspaces.names") {
      return selected(m_model, "output.workspaces") == "Named";
    }
    if (s.id == "output.min_workspaces") {
      return selected(m_model, "output.workspaces") == "Dynamic";
    }
    if (s.id == "output.workspaces.count") {
      return selected(m_model, "output.workspaces") == "Fixed count";
    }
    if (s.id == "wallpaper.automation.interval_seconds" || s.id == "wallpaper.automation.order") {
      return enabled(m_model, "wallpaper.automation.enabled");
    }
    if (s.id == "dock.position"
        || s.id == "dock.icon_size"
        || s.id == "dock.auto_hide_mode"
        || s.id == "dock.magnification") {
      return enabled(m_model, "dock.enabled");
    }
    if (s.id == "input.focus.hover_raises") {
      return selected(m_model, "input.focus.follows_mouse") != "Off";
    }
    if (s.id == "input.focus.hover_raise_delay_ms") {
      return enabled(m_model, "input.focus.hover_raises") && selected(m_model, "input.focus.follows_mouse") != "Off";
    }
    if (s.id == "idle.behavior.lock.timeout") {
      return enabled(m_model, "idle.behavior.lock.enabled");
    }
    if (s.id == "idle.behavior.screen-off.timeout") {
      return enabled(m_model, "idle.behavior.screen-off.enabled");
    }
    if (s.id == "shell.clipboard_history_max_entries" || s.id == "shell.clipboard_keep_from_closed_apps") {
      return enabled(m_model, "shell.clipboard_enabled");
    }
    if (s.id == "nightlight.temperature_night" || s.id == "nightlight.temperature_day" || s.id == "nightlight.force") {
      return enabled(m_model, "nightlight.enabled");
    }
    if (s.id == "network.active") {
      return enabled(m_model, "network.wifi");
    }
    return true;
  }

  std::unique_ptr<Node> SettingsWindow::control(const Setting& s, const Setting* upper) {
    const Value& value = m_model.get(s);
    const bool active = controlEnabled(s);
    const auto width = m_model.editingRule(s) ? 310.F : std::clamp(m_contentWidth * .43F, 232.F, 310.F);
    switch (s.control) {
    case Control::List:
      return column(0);
    case Control::MultiSelect:
      return checkChoices(m_model, s, [this, &s](StringList next) { change(s, std::move(next)); });
    case Control::Toggle: {
      auto t = std::make_unique<Toggle>();
      t->setCheckedImmediate(std::get<bool>(value));
      t->setEnabled(active);
      t->setTabFocusKey(s.id);
      auto* ptr = t.get();
      t->setOnChange([this, &s, ptr](bool v) {
        if (!m_model.set(s, v)) {
          ptr->setCheckedImmediate(std::get<bool>(m_model.get(s)));
          feedback(i18n::tr("settings.displays.keep-one"), Notice::Warning);
          return;
        }
        commitSetting(s);
        feedback();
        if (s.page == "profile") {
          m_chromeDirty = true;
        }
        m_previewDirty = true;
        // Dependent controls need their enabled states recomputed.
        if (affectsControlState(s)) {
          requestBody(true);
        } else {
          m_surface.requestLayout();
        }
      });
      return t;
    }
    case Control::FontFamily:
    case Control::FontWeight:
      return fontControl(m_model, s, width, active, [this, &s](const Value& next) { change(s, next); });
    case Control::Segmented:
    case Control::Choice: {
      auto choices = s.page == "displays" ? m_model.displayChoices(s) : s.choices;
      if (s.animationCurve()) {
        for (const auto& name : m_model.animationCurves) {
          if (!std::ranges::contains(choices, name)) {
            choices.push_back(name);
          }
        }
      }
      if (m_model.editingRule(s)
          && !s.commonRuleSetting()
          && (choices.front() == "Any" || choices.front() == "Inherit")) {
        choices.erase(choices.begin());
      }
      if (s.id == "animation.workspaces.style" && selected(m_model, "animation.workspaces.effect").empty()) {
        std::erase(choices, "Reveal");
      }
      if (s.outputSelector()) {
        for (auto& name : m_model.outputNames()) {
          choices.push_back(std::move(name));
        }
      }
      const auto& current = std::get<std::string>(value);
      if (!std::ranges::contains(choices, current)) {
        choices.push_back(current);
      }
      const auto index = static_cast<std::size_t>(std::ranges::find(choices, current) - choices.begin());
      StringList labels;
      if (s.id == "shell.lang") {
        labels.reserve(s.choices.size());
        for (const auto& lang : s.choices) {
          labels.push_back(
              lang.empty() ? i18n::tr("settings.options.system-language") : i18n::tr("settings.languages." + lang)
          );
        }
      } else if (s.id == "audio.sound_theme") {
        for (const auto& id : s.choices) {
          labels.push_back(soundThemes().at(id));
        }
      } else if (s.id == "audio.spectrum_frame_rate") {
        for (const auto& fps : s.choices) {
          labels.push_back(i18n::tr("settings.schema.audio.spectrum-frame-rate.option", "fps", fps));
        }
      } else {
        labels = s.id == "theme.builtin" ? choices : optionLabels(choices);
      }
      if (s.commonRuleSetting() && choices.front() == "Inherit") {
        labels.front() = i18n::tr("settings.rules.unchanged");
      }
      if (s.id == "general.mod_key") {
        for (std::size_t i = 0; i < choices.size(); ++i) {
          const auto count = m_model.bindings.overlaps(choices[i]).size();
          if (count) {
            labels[i] += " · " + i18n::trp("settings.bindings.overlap-option", static_cast<long>(count));
          }
        }
      }
      if (s.control == Control::Segmented) {
        auto segments = std::make_unique<Segmented>();
        segments->setCompact(true);
        segments->setFontSize(Style::fontSizeCaption);
        for (const auto& label : labels) {
          segments->addOption(label);
        }
        segments->setEnabled(active);
        segments->setSelectedIndexSilently(index);
        segments->focusArea()->setTabFocusKey(s.id);
        segments->setOnChange([this, &s, choices](std::size_t i) { change(s, choices.at(i)); });
        const auto size = segments->measure(m_surface.renderTarget().renderer(), LayoutConstraints::unconstrained());
        if (size.width <= (m_contentWidth < 650 ? m_contentWidth - 48 : m_contentWidth * .55F)) {
          return segments;
        }
      }
      return ui::select({
          .options = std::move(labels),
          .selectedIndex = index,
          .fontSize = Style::fontSizeCaption,
          .enabled = active,
          .width = width,
          .height = Style::controlHeight,
          .onSelectionChanged = [this, &s, choices = std::move(choices)](std::size_t i, std::string_view) {
            change(s, choices.at(i));
          },
      });
    }
    case Control::Stepper: {
      auto stepper = std::make_unique<Stepper>();
      stepper->setRange(s.minimum, s.maximum);
      stepper->setStep(s.step);
      stepper->setValue(std::get<int>(value));
      stepper->setValueSuffix(s.unit);
      stepper->setEnabled(active);
      stepper->setSize(std::min(186.F, width), 38);
      stepper->setOnValueChanged([this, &s](int n) {
        m_model.set(s, n);
        m_previewDirty = true;
        feedback();
      });
      stepper->setOnValueCommitted([this, &s](int) {
        commitSetting(s);
        if (s.page == "panels" || s.page == "dock" || s.page == "displays") {
          requestBody(true);
        }
      });
      return stepper;
    }
    case Control::Length: {
      auto controls = row(7);
      const auto spec = std::get<std::string>(value);
      const bool percent = spec.ends_with('%');
      const int n = parseLengthValue(spec);
      auto stepper = std::make_unique<Stepper>();
      stepper->setRange(0, percent ? 49 : s.maximum);
      stepper->setStep(1);
      stepper->setValue(n);
      stepper->setSize(160, 38);
      stepper->setEnabled(active);
      stepper->setOnValueChanged([this, &s, percent](int v) {
        m_model.set(s, std::to_string(v) + (percent ? "%" : "px"));
        m_previewDirty = true;
        feedback();
      });
      stepper->setOnValueCommitted([this](int) { requestBody(true); });
      controls->addChild(std::move(stepper));
      auto unit = std::make_unique<Select>();
      unit->setOptions({"px", "%"});
      unit->setSelectedIndexSilently(percent ? 1 : 0);
      unit->setSize(82, 38);
      unit->setEnabled(active);
      unit->setOnSelectionChanged([this, &s](std::size_t i, std::string_view) {
        const int v = parseLengthValue(std::get<std::string>(m_model.get(s)));
        m_model.set(s, std::to_string(std::min(v, i ? 49 : s.maximum)) + (i ? "%" : "px"));
        requestBody(true);
      });
      controls->addChild(std::move(unit));
      return controls;
    }
    case Control::OptionalStepper: {
      auto controls = row(7);
      const auto n = std::get<std::optional<int>>(value);
      auto mode = std::make_unique<Select>();
      mode->setOptions({i18n::tr("settings.controls.automatic"), i18n::tr("settings.controls.custom")});
      mode->setSelectedIndexSilently(n ? 1 : 0);
      mode->setSize(132, 38);
      mode->setEnabled(active);
      mode->setOnSelectionChanged([this, &s](std::size_t i, std::string_view) {
        m_model.set(s, i ? std::optional<int>(std::clamp(12, s.minimum, s.maximum)) : std::optional<int>{});
        if (m_model.ruleDraft) {
          m_pickerFocus = s.id;
          m_pickerDirty = true;
          m_surface.requestLayout();
          return;
        }
        commitSetting(s);
        requestBody(true);
      });
      if (!m_model.ruleDraft || !n) {
        controls->addChild(std::move(mode));
      }
      if (n) {
        auto stepper = std::make_unique<Stepper>();
        stepper->setRange(
            s.minimum,
            s.id == "appearance.title_bar.button_size" ? std::get<int>(m_model.get("appearance.title_bar.height"))
                                                       : s.maximum
        );
        stepper->setValue(*n);
        stepper->setStep(1);
        stepper->setValueSuffix(s.unit);
        stepper->setEnabled(active);
        stepper->setSize(148, 38);
        stepper->setOnValueChanged([this, &s](int v) {
          m_model.set(s, std::optional<int>{v});
          m_previewDirty = true;
          feedback();
        });
        stepper->setOnValueCommitted([this, &s](int) { commitSetting(s); });
        controls->addChild(std::move(stepper));
      }
      return controls;
    }
    case Control::Range: {
      std::function<void()> onCommit;
      if (s.owner == Owner::Compositor) {
        onCommit = [this, &s] {
          commitSetting(s);
          if (s.id == "appearance.title_bar.height") {
            requestBody(true);
          }
        };
      } else if ((s.page == "panels" || s.page == "dock") && !m_model.monitorScope(s.page == "dock").empty()) {
        onCommit = [this] { requestBody(true); };
      }
      return sliderControl(
          m_model, s, upper, active,
          [this] {
            m_previewDirty = true;
            feedback();
          },
          std::move(onCommit)
      );
    }
    case Control::Color: {
      const auto& current = std::get<std::string>(value);
      auto controls = column(7);
      controls->setSize(width, 0);
      std::vector<std::string> labels{i18n::tr("settings.controls.default-color")}, tokens{""};
      std::vector<ColorSpec> indicators{clearColorSpec()};
      for (const auto& role : kColorRoleTokens) {
        labels.push_back(i18n::tr("settings.controls.colors." + i18n::keySegment(role.token)));
        tokens.emplace_back(
            s.owner == Owner::Compositor ? formatRgbaHex(resolveColorSpec(colorSpecFromRole(role.role)))
                                         : std::string(role.token)
        );
        indicators.push_back(colorSpecFromRole(role.role));
      }
      const bool custom = current.starts_with('#');
      labels.push_back(custom ? current : i18n::tr("settings.controls.custom-color"));
      tokens.emplace_back("custom");
      Color parsed;
      indicators.push_back(
          custom && tryParseHexColor(current, parsed) ? fixedColorSpec(parsed) : colorSpecFromRole(ColorRole::Primary)
      );
      auto select = std::make_unique<Select>();
      select->setOptions(labels);
      select->setOptionIndicators(indicators);
      select->setSize(width, 38);
      select->setEnabled(active);
      auto it = std::ranges::find(tokens, current);
      select->setSelectedIndexSilently(
          custom                   ? labels.size() - 1
              : it == tokens.end() ? 0
                                   : static_cast<std::size_t>(std::distance(tokens.begin(), it))
      );
      select->setOnSelectionChanged([this, &s, tokens](std::size_t i, std::string_view) {
        const auto& token = tokens.at(i);
        m_model.set(s, token == "custom" ? formatRgbHex(palette.primary) : token);
        if (m_model.editingRule(s)) {
          refreshRule(s.id);
          return;
        }
        commitSetting(s);
        requestBody(true);
      });
      controls->addChild(std::move(select));
      if (custom) {
        auto input = std::make_unique<Input>();
        input->setSize(width, 38);
        input->setValue(current);
        input->setPlaceholder("#RRGGBB");
        input->setEnabled(active);
        auto* ptr = input.get();
        input->setSubmitOnEnter(true);
        input->setSubmitOnFocusLoss(true);
        input->setOnSubmit([this, &s, ptr](const std::string& v) {
          if (s.owner == Owner::Compositor && v != std::get<std::string>(m_model.get(s))) {
            if (m_model.set(s, v)) {
              commitSetting(s);
            } else {
              ptr->setInvalid(true);
            }
          }
        });
        input->setOnChange([this, &s, ptr](const std::string& v) {
          Color color;
          const bool valid = v.starts_with('#') && tryParseHexColor(v, color);
          ptr->setInvalid(!valid);
          if (m_model.editingRule(s)) {
            m_model.set(s, v);
            return;
          }
          if (valid && s.owner != Owner::Compositor) {
            m_model.set(s, v);
            m_previewDirty = true;
            m_surface.requestLayout();
          }
        });
        controls->addChild(std::move(input));
      }
      return controls;
    }
    case Control::Text: {
      if (s.id == "window_rule[].default_scratchpad") {
        return scratchpadSelect(std::get<std::string>(value), width, true, [this, &s](const auto& name) {
          change(s, name);
        });
      }
      if (s.pathKind() != PathKind::None) {
        return pathControl(s, width, active);
      }
      auto input = std::make_unique<Input>();
      input->setValue(std::get<std::string>(value));
      input->setSize(width, 38);
      input->setFontSize(13);
      input->setEnabled(active);
      input->inputArea()->setTabFocusKey(s.id);
      if (m_model.editingRule(s)) {
        input->setPlaceholder(s.commonRuleSetting() ? i18n::tr("settings.rules.unchanged") : s.description());
        input->setClearButtonEnabled(true);
        input->setOnChange([this, &s](const std::string& text) { m_model.set(s, text); });
        return input;
      }
      if (s.owner == Owner::Compositor) {
        input->setSubmitOnEnter(true);
        input->setSubmitOnFocusLoss(true);
        auto* box = input.get();
        input->setOnSubmit([this, &s, box](const std::string& text) {
          if (text == std::get<std::string>(m_model.get(s))) {
            return;
          }
          if (s.id == "scratchpad[].name") {
            if (const auto error = m_model.scratchpadNameError(text)) {
              box->setInvalid(true);
              feedback(*error, Notice::Warning);
              return;
            }
          }
          if (!m_model.set(s, text)) {
            box->setInvalid(true);
            return;
          }
          commitSetting(s);
          feedback();
          requestBody(true);
        });
        input->setOnChange([box](const auto&) { box->setInvalid(false); });
        return input;
      }
      input->setOnChange([this, &s](const std::string& v) {
        m_model.set(s, v);
        if (s.id == "profile.display_name") {
          m_previewDirty = true;
        }
        feedback();
      });
      return input;
    }
    case Control::Application: {
      const auto& app = application(std::get<std::string>(value));
      auto b = row(8);
      b->setSize(width, 0);
      b->addChild(icon(app.icon, 22, ColorRole::OnSurfaceVariant));
      auto name = text(app.name, 14, ColorRole::OnSurface, FontWeight::Medium, 0);
      name->setFlexGrow(1);
      b->addChild(std::move(name));
      b->addChild(button(
          i18n::tr("settings.controls.change"), "chevron-right", [this, &s] { beginAppPicker(s); },
          ButtonVariant::Outline, 36
      ));
      return b;
    }
    }
    return {};
  }

  void SettingsWindow::change(const Setting& s, const Value& value) {
    if (s.owner == Owner::Compositor && m_model.get(s) == value) {
      requestBody(true);
      return;
    }
    if (!m_model.set(s, value)) {
      requestBody(true);
      feedback(i18n::tr("settings.controls.unavailable"), Notice::Warning);
      return;
    }
    if (m_model.editingRule(s)) {
      if (m_model.get(s) != value) {
        m_pickerFocus = s.id;
        m_pickerDirty = true;
        m_surface.requestLayout();
      }
      return;
    }
    commitSetting(s);
    feedback();
    if (s.id == "general.mod_key") {
      const auto count = m_model.bindings.overlaps(std::get<std::string>(m_model.get(s))).size();
      if (count && !m_umbrielFailure) {
        feedback(i18n::trp("settings.bindings.overlap-count", static_cast<long>(count)), Notice::Warning);
      }
      requestBody(true);
    } else if (s.id == "theme.mode" || s.id == "theme.builtin" || s.id == "theme.source") {
      synchronizeTheme();
      m_chromeDirty = true;
      requestBody(true);
    } else if (s.id == "shell.lang") {
      synchronizeLanguage();
    } else if (s.id == "shell.font_family") {
      changeFont();
    } else if (s.control == Control::FontFamily) {
      requestBody(true);
    } else if (s.page == "profile") {
      m_chromeDirty = true;
      requestBody(true);
    } else if (affectsControlState(s)) {
      requestBody(true);
    } else {
      m_previewDirty = true;
      m_surface.requestLayout();
    }
  }
  void SettingsWindow::changeFont() {
    const auto family = selected(m_model, "shell.font_family");
    if (family.empty()) {
      ::text::refreshSystemFont();
    }
    m_render.setTextFontFamily(::text::resolveFontFamily(family));
    m_chromeDirty = true;
    requestBody(true);
  }

  void SettingsWindow::synchronizeLanguage() {
    i18n::Service::instance().setLanguage(selected(m_model, "shell.lang"));
    m_surface.setTitle(i18n::tr("settings.window.title"));
    m_chromeDirty = true;
    requestBody(true);
  }

  void SettingsWindow::synchronizeTheme() {
    const auto light = selected(m_model, "theme.mode") == "Light";
    m_theme(light, selected(m_model, "theme.source") == "Built-in" ? selected(m_model, "theme.builtin") : "Pollen");
    m_chromeDirty = true;
    m_surface.requestLayout();
  }

} // namespace pollen
