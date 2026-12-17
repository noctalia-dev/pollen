#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "settings_window.h"
#include "ui/controls/input.h"
#include "ui/controls/select.h"
#include "ui/controls/slider.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "ui_parts.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <format>
#include <ranges>

namespace pollen {
  using namespace parts;
  namespace {
    std::string valueLabel(const Setting& s, int n) {
      if (s.unit == " × 0.1 px") {
        return std::format("{:.1f} px", n / 10.0);
      }
      if (s.unit == " × 0.01 px") {
        return std::format("{:.2f} px", n / 100.0);
      }
      if (s.unit == " × 0.01") {
        return std::format("{:.2f}", n / 100.0);
      }
      return std::to_string(n) + s.unit;
    }
  } // namespace
  void
  SettingsWindow::addSection(Flex& content, const std::vector<const Setting*>& definitions, const std::string& group) {
    std::vector<const Setting*> visible;
    for (const auto* s : definitions) {
      if ((s->page == "panels" || s->page == "dock" || (s->page == "workspaces" && s->id.starts_with("output.")))
          && s->id != m_highlight
          && !controlEnabled(*s)) {
        continue;
      }
      visible.push_back(s);
    }
    if (visible.empty()) {
      return;
    }
    auto section = column(9);
    if (!group.empty()) {
      section->addChild(
          text(i18n::tr("settings.navigation.groups." + group), 16, ColorRole::OnSurface, FontWeight::SemiBold)
      );
    }
    auto rows = card(5, 0);
    for (const auto* s : visible) {
      rows->addChild(settingRow(*s));
      if (s != visible.back()) {
        rows->addChild(dividerLine(1));
      }
    }
    section->addChild(std::move(rows));
    content.addChild(std::move(section));
  }
  std::unique_ptr<Node> SettingsWindow::settingRow(const Setting& s) {
    if (s.control == Control::List) {
      auto block = column(10);
      block->setPadding(12);
      block->addChild(copyBlock(s.title(), s.description(), 14));
      if (controlEnabled(s)) {
        addListEditor(*block, s);
      } else {
        block->addChild(text(i18n::tr("settings.controls.unused"), 13, ColorRole::OnSurfaceVariant));
      }
      if (m_highlight == s.id) {
        m_highlightNode = block.get();
      }
      return block;
    }
    auto line = m_contentWidth < 650 ? column(10) : row(16);
    line->setPadding(12, 12);
    line->setMinHeight(64);
    auto copy = copyBlock(s.title(), s.description(), 14);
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
    line->addChild(std::move(copy));
    if (m_highlight == s.id) {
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
                          : i18n::tr("settings.controls.lock-widgets-unavailable")
              );
            },
            ButtonVariant::Outline
        ));
      }
      controls->addChild(control(s));
      line->addChild(std::move(controls));
    } else {
      line->addChild(control(s));
    }
    return line;
  }

  bool SettingsWindow::controlEnabled(const Setting& s) const {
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
      return selected(m_model, "bar.auto_hide_mode") == "When pointer leaves";
    }
    if (s.id == "bar.show_on_workspace_switch" || s.id == "bar.auto_hide_reserve_space") {
      return selected(m_model, "bar.auto_hide_mode") != "Never";
    }
    if (s.id == "dock.auto_hide_reveal_delay_ms") {
      return selected(m_model, "dock.auto_hide_mode") != "Never";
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

  std::unique_ptr<Node> SettingsWindow::control(const Setting& s) {
    const Value& value = m_model.get(s);
    const bool active = controlEnabled(s);
    const auto width = std::clamp(m_contentWidth * .43F, 232.F, 310.F);
    switch (s.control) {
    case Control::List:
      return column(0);
    case Control::Toggle: {
      auto t = std::make_unique<Toggle>();
      t->setCheckedImmediate(std::get<bool>(value));
      t->setEnabled(active);
      t->setTabFocusKey(s.id);
      auto* ptr = t.get();
      t->setOnChange([this, &s, ptr](bool v) {
        if (!m_model.set(s, v)) {
          ptr->setCheckedImmediate(std::get<bool>(m_model.get(s)));
          feedback(i18n::tr("settings.displays.keep-one"));
          return;
        }
        feedback();
        if (s.page == "profile") {
          m_chromeDirty = true;
        }
        m_previewDirty = true;
        // Dependent controls need their enabled states recomputed.
        if (s.page == "panels"
            || s.page == "dock"
            || s.id == "lockscreen.enabled"
            || s.id == "lockscreen_widgets.enabled"
            || s.id == "layout.stacking.drop_zones"
            || s.id == "input.touchpad.enabled"
            || s.id.starts_with("hot_corners.")
            || s.id == "idle.behavior.lock-and-suspend.enabled"
            || s.id == "backdrop.enabled"
            || s.id == "shell.settings_expand_all_groups"
            || s.id == "shell.circular_avatar"
            || s.page == "displays"
            || s.id == "wallpaper.automation.enabled"
            || s.id == "input.focus.hover_raises"
            || s.id == "idle.behavior.lock.enabled"
            || s.id == "idle.behavior.screen-off.enabled"
            || s.id == "nightlight.enabled"
            || s.id == "network.wifi"
            || s.id == "shell.clipboard_enabled") {
          requestBody(true);
        } else {
          m_surface.requestLayout();
        }
      });
      return t;
    }
    case Control::Choice: {
      const auto it = std::ranges::find(s.choices, std::get<std::string>(value));
      const auto index = static_cast<std::size_t>(std::distance(s.choices.begin(), it));
      auto c = std::make_unique<Select>();
      if (s.id == "shell.lang") {
        StringList labels;
        labels.reserve(s.choices.size());
        for (const auto& lang : s.choices) {
          labels.push_back(
              lang.empty() ? i18n::tr("settings.options.system-language") : i18n::tr("settings.languages." + lang)
          );
        }
        c->setOptions(labels);
      } else {
        c->setOptions(s.id == "theme.builtin" ? s.choices : optionLabels(s.choices));
      }
      c->setSelectedIndexSilently(index);
      c->setEnabled(active);
      c->setSize(width, 38);
      c->setControlHeight(38);
      c->setFontSize(13);
      c->setOnSelectionChanged([this, &s](std::size_t i, std::string_view) { change(s, s.choices.at(i)); });
      return c;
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
      int n = std::stoi(spec);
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
        const int v = std::stoi(std::get<std::string>(m_model.get(s)));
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
        requestBody(true);
      });
      controls->addChild(std::move(mode));
      if (n) {
        auto stepper = std::make_unique<Stepper>();
        stepper->setRange(s.minimum, s.maximum);
        stepper->setValue(*n);
        stepper->setStep(1);
        if (s.page == "panels" || s.page == "dock") {
          stepper->setValueSuffix("px");
        }
        stepper->setEnabled(active);
        stepper->setSize(148, 38);
        stepper->setOnValueChanged([this, &s](int v) {
          m_model.set(s, std::optional<int>{v});
          m_previewDirty = true;
          feedback();
        });
        controls->addChild(std::move(stepper));
      }
      return controls;
    }
    case Control::Range: {
      auto container = row(8);
      auto slider = std::make_unique<Slider>();
      slider->setSize(width - 64, 38);
      slider->setRange(s.minimum, s.maximum);
      slider->setStep(s.step);
      slider->setValue(std::get<int>(value));
      slider->setEnabled(active);
      slider->setWheelAdjustEnabled(false);
      if ((s.page == "panels" || s.page == "dock") && !m_model.monitorScope(s.page == "dock").empty()) {
        slider->setOnDragEnd([this] { requestBody(true); });
      }
      auto shown = text(valueLabel(s, std::get<int>(value)), 13, ColorRole::OnSurfaceVariant);
      shown->setMinWidth(78);
      auto* label = shown.get();
      slider->setOnValueChanged([this, &s, label](double v) {
        const auto n = static_cast<int>(std::lround(v));
        if (m_model.set(s, n)) {
          label->setText(valueLabel(s, n));
          feedback();
          m_previewDirty = true;
          m_surface.requestLayout();
        }
      });
      container->addChild(std::move(slider));
      container->addChild(std::move(shown));
      return container;
    }
    case Control::Color: {
      const auto& current = std::get<std::string>(value);
      auto controls = column(7);
      controls->setSize(width, 0);
      std::vector<std::string> labels{i18n::tr("settings.controls.default-color")}, tokens{""};
      std::vector<ColorSpec> indicators{clearColorSpec()};
      for (const auto& role : kColorRoleTokens) {
        labels.push_back(i18n::tr("settings.controls.colors." + i18n::keySegment(role.token)));
        tokens.emplace_back(role.token);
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
        requestBody(true);
      });
      controls->addChild(std::move(select));
      if (custom) {
        auto input = std::make_unique<Input>();
        input->setSize(width, 38);
        input->setValue(current);
        input->setPlaceholder("#RRGGBB");
        auto* ptr = input.get();
        input->setOnChange([this, &s, ptr](const std::string& v) {
          Color color;
          const bool valid = v.starts_with('#') && tryParseHexColor(v, color);
          ptr->setInvalid(!valid);
          if (valid) {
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
      if (s.pathKind() != PathKind::None) {
        return pathControl(s, width, active);
      }
      auto input = std::make_unique<Input>();
      input->setValue(std::get<std::string>(value));
      input->setSize(width, 38);
      input->setFontSize(13);
      input->setEnabled(active);
      input->inputArea()->setTabFocusKey(s.id);
      if (m_model.collections.contains(s.page) || s.page == "displays") {
        input->setSubmitOnEnter(true);
        input->setSubmitOnFocusLoss(true);
        input->setOnSubmit([this](const auto&) { requestBody(true); });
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

  void SettingsWindow::change(const Setting& s, Value value) {
    if (!m_model.set(s, std::move(value))) {
      feedback(i18n::tr("settings.controls.unavailable"));
      return;
    }
    feedback();
    if (s.id == "theme.mode" || s.id == "theme.builtin" || s.id == "theme.source") {
      synchronizeTheme();
      m_chromeDirty = true;
      requestBody(true);
    } else if (s.id == "shell.lang") {
      synchronizeLanguage();
    } else if (s.id == "shell.font_family") {
      changeFont();
    } else if (s.page == "profile") {
      m_chromeDirty = true;
      requestBody(true);
    } else if (
        s.page == "panels"
        || s.page == "dock"
        || s.page == "displays"
        || s.id == "layout.mode"
        || s.id == "output.workspaces"
        || s.id == "input.focus.follows_mouse"
    ) {
      requestBody(true);
    } else {
      m_previewDirty = true;
      m_surface.requestLayout();
    }
  }
  void SettingsWindow::changeFont() {
    const auto family = selected(m_model, "shell.font_family");
    m_render.setTextFontFamily(family == "System default" || family == "Sans Serif" ? "sans-serif" : family);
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

  void SettingsWindow::addDisplayActions(Flex& content) {
    if (!m_model.displayDirty() && !m_model.displayPreviewing()) {
      return;
    }
    auto panel = card(12, 8);
    panel->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
    auto line = row(12);
    line->addChild(icon("device-desktop", 22));
    auto copy = column(4);
    copy->setFlexGrow(1);
    if (m_model.displayPreviewing()) {
      copy->addChild(
          text(i18n::tr("settings.displays.keep-question"), 15, ColorRole::OnSurface, FontWeight::SemiBold, 0)
      );
      auto label = text(
          i18n::trp("settings.displays.countdown", m_seconds), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
      );
      m_countdown = label.get();
      copy->addChild(std::move(label));
    } else {
      copy->addChild(text(i18n::tr("settings.displays.ready"), 15, ColorRole::OnSurface, FontWeight::SemiBold, 0));
      copy->addChild(
          text(i18n::tr("settings.displays.review"), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0)
      );
    }
    line->addChild(std::move(copy));
    auto actions = row(6);
    if (m_model.displayPreviewing()) {
      actions->addChild(button(
          i18n::tr("settings.displays.revert"), "arrow-back-up", [this] { revertDisplays(); }, ButtonVariant::Outline,
          34
      ));
      actions->addChild(
          button(i18n::tr("settings.displays.keep"), "check", [this] { keepDisplays(); }, ButtonVariant::Primary, 34)
      );
    } else {
      actions->addChild(button(
          i18n::tr("settings.displays.discard"), "x",
          [this] {
            m_model.discardDisplayDraft();
            feedback(i18n::tr("settings.displays.discarded"));
            requestBody(true);
          },
          ButtonVariant::Ghost, 34
      ));
      actions->addChild(button(
          i18n::tr("settings.displays.preview"), "device-desktop", [this] { previewDisplays(); },
          ButtonVariant::Primary, 34
      ));
    }
    panel->addChild(std::move(line));
    panel->addChild(std::move(actions));
    content.addChild(std::move(panel));
  }

  void SettingsWindow::addDisplayMap(Flex& content) {
    auto map = card(16, 12);
    auto header = row(8);
    header->addChild(text(i18n::tr("settings.displays.arrangement"), 16, ColorRole::OnSurface, FontWeight::SemiBold));
    header->addChild(ui::spacer());
    auto swap = button(
        i18n::tr("settings.displays.swap"), "arrows-exchange",
        [this] {
          if (m_model.swapDisplays()) {
            requestBody(true);
          }
        },
        ButtonVariant::Outline, 32
    );
    swap->setEnabled(!m_model.displayPreviewing());
    header->addChild(std::move(swap));
    map->addChild(std::move(header));
    auto monitors = row(16);
    monitors->setJustify(FlexJustify::Center);
    for (std::size_t slot = 0; slot < 2; ++slot) {
      const auto i = m_model.reversedDisplays() ? 1 - slot : slot;
      const bool active = i == m_model.selectedDisplay();
      auto monitor = column(8);
      const float width = i == 0 ? std::min(240.F, m_contentWidth * .45F) : std::min(190.F, m_contentWidth * .35F);
      monitor->setSize(width, 0);
      auto b = button(
          i == 0 ? "1  ·  DP-1" : "2  ·  eDP-1", "device-desktop",
          [this, i] {
            m_model.selectDisplay(i);
            requestBody(true);
          },
          active ? ButtonVariant::Primary : ButtonVariant::Outline, i == 0 ? 108 : 82
      );
      b->setGlyphSize(28);
      b->setSelected(active);
      monitor->addChild(std::move(b));
      monitor->addChild(text(
          i == 0 ? i18n::tr("settings.displays.external") : i18n::tr("settings.displays.built-in"), 13,
          ColorRole::OnSurfaceVariant
      ));
      monitors->addChild(std::move(monitor));
    }
    map->addChild(std::move(monitors));
    map->addChild(text(
        i18n::tr("settings.displays.editing", "name", m_model.selectedDisplay() == 0 ? "DP-1" : "eDP-1"), 13,
        ColorRole::Primary, FontWeight::Medium
    ));
    map->addChild(
        text(i18n::tr("settings.displays.instructions"), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 3)
    );
    content.addChild(std::move(map));
  }
  void SettingsWindow::previewDisplays() {
    if (!m_model.beginDisplayPreview()) {
      return;
    }
    m_seconds = 15;
    m_displayTimer.startRepeating(std::chrono::seconds(1), [this] {
      if (--m_seconds <= 0) {
        revertDisplays();
        feedback(i18n::tr("settings.displays.timeout"));
      } else if (m_countdown) {
        m_countdown->setText(i18n::trp("settings.displays.countdown", m_seconds));
        m_surface.requestLayout();
      }
    });
    requestBody(true);
    m_actionsDirty = true;
  }
  void SettingsWindow::keepDisplays() {
    m_displayTimer.stop();
    m_model.keepDisplays();
    feedback(i18n::tr("settings.displays.kept"));
    requestBody(true);
  }
  void SettingsWindow::revertDisplays() {
    m_displayTimer.stop();
    m_model.revertDisplays();
    feedback(i18n::tr("settings.displays.restored"));
    requestBody(true);
  }

} // namespace pollen
