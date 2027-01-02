#include "ui/setting_controls.h"

#include "app/config_sync.h"
#include "app/toast.h"
#include "catalog/theme_index.h"
#include "catalog/value_codec.h"
#include "core/files/file_chooser.h"
#include "dialogs/dialogs.h"
#include "features/apps/app_dialogs.h"
#include "features/apps/app_icon.h"
#include "features/apps/startup_view.h"
#include "features/cursors/picker.h"
#include "features/environment/view.h"
#include "features/notifications/view.h"
#include "features/scratchpads/scratchpad_controls.h"
#include "features/widgets/widget_labels.h"
#include "i18n/i18n.h"
#include "icons/desktop_entry.h"
#include "model/setting_options.h"
#include "pollen-desktop-ipc/recording.h"
#include "render/render_context.h"
#include "ui/action_overlay.h"
#include "ui/controls/input.h"
#include "ui/controls/list_editor.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "ui/font_control.h"
#include "ui/picker_field.h"
#include "ui/style.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <ranges>

namespace pollen {
  using namespace parts;
  using parts::text;

  namespace {
    // Widget editors use pseudo-pages with no navigation entry; they get default page metadata.
    const Page& pageOf(const Setting& s) {
      static const Page none{};
      const auto* found = findPage(s.page);
      return found ? *found : none;
    }

    // A picker can outlive the widget editor or a switch to another display.
    auto pickerTarget(const Model& model, const Setting& field) {
      return [&model, catalog = field.widget ? widgetCatalog() : nullptr, widget = model.selectedWidget(),
              bar = model.selectedBar(), scope = model.monitorScope()] {
        return !catalog
            || (catalog == widgetCatalog()
                && widget == model.selectedWidget()
                && bar == model.selectedBar()
                && scope == model.monitorScope());
      };
    }

  } // namespace

  SettingControls::SettingControls(PageHost page, SettingControlsHost host)
      : m_page(std::move(page)), m_host(std::move(host)), m_palettes(m_page), m_templates(m_page) {}

  std::unique_ptr<Flex> SettingControls::settingCopy(const Setting& s) {
    const auto& model = m_page.model;
    auto hint = umbriel::displayHint(m_page.config.umbriel().feedback(), model, s);
    auto copy = copyBlock(s.title(), hint.empty() ? s.description() : i18n::tr(hint), Style::fontSizeBody);
    if (const auto* notice = m_templates.styleNotice(s)) {
      copy->addChild(
          text(i18n::tr(notice), Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0)
      );
    }
    if (s.placeholder()) {
      copy->addChild(text(i18n::tr("settings.controls.placeholder"), Style::fontSizeCaption, ColorRole::Primary));
    }
    if (auto hintText = displayException(model, s); !hintText.empty()) {
      copy->addChild(text(hintText, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0));
    }
    const bool widget = s.storage == Storage::Widget;
    const bool display = !model.monitorScope().empty();
    if (display && s.surface() && !model.inherited(s)) {
      copy->addChild(text(
          i18n::tr("settings.controls.only-on-display", "name", model.monitorScope()), Style::fontSizeCaption,
          ColorRole::Primary
      ));
    }
    // Dropdowns outside widgets list their default as an option. The font picker has no such entry.
    const bool resettable = s.storage == Storage::Plugin
        || (widget ? (display || !s.inheritsFrom.empty()) && s.control != Control::Color
                   : s.control == Control::FontFamily || (display && s.surface()));
    if (!resettable || !model.changed(s)) {
      return copy;
    }
    auto reset = resetButton(s.title(), s.id + ".reset", [this, &s] {
      if (!m_page.config.canEditDesktop()) {
        return;
      }
      m_page.model.resetField(s);
      m_page.config.commit(s);
      m_host.previewChanged();
    });
    reset->setEnabled(m_page.config.canEditDesktop());
    auto line = row(Style::spaceXs);
    line->setFlexGrow(1);
    line->addChild(std::move(copy));
    line->addChild(std::move(reset));
    return line;
  }

  void SettingControls::addSections(
      Flex& content, const std::vector<const Setting*>& all, bool nested, std::unique_ptr<Node> reset
  ) {
    std::vector<std::vector<const Setting*>> groups;
    for (const auto* field : all) {
      if (field->id != m_page.navigation.highlight() && !m_page.model.isVisible(*field)) {
        continue;
      }
      auto group = std::ranges::find_if(groups, [&](const auto& rows) { return rows.front()->group == field->group; });
      if (group == groups.end()) {
        groups.push_back({field});
      } else {
        group->push_back(field);
      }
    }
    for (const auto& rows : groups) {
      if (std::ranges::contains(barSlots, std::string_view(rows.front()->id), &BarSlot::id)) {
        m_host.addBarSections(content);
        continue;
      }
      std::string title;
      const auto& group = rows.front()->group;
      if (group == "selected-display" || group == "per-monitor-setup") {
        const auto index =
            group == "selected-display" ? m_page.model.selectedDisplay() : m_page.model.workspaceOutput();
        title = i18n::tr("settings.displays.settings-for", "name", m_page.model.monitors().at(index).name);
      } else if (reset || groups.size() > 1 || group == "workspace-behavior") {
        title = i18n::tr("settings.navigation.groups." + group);
      }
      auto& section = nested ? subgroup(content, title) : optionGroup(content, title, {}, nullptr, std::move(reset));
      addSettingRows(section, rows);
      // Clicks that pass through the bar never reach its actions.
      if (group == "empty-space" && !std::get<bool>(m_page.model.get(*rows.front()))) {
        m_host.addEmptySpaceActions(section);
      }
      if (group == "file-type-associations") {
        auto browse = linkRow(icon("search"), i18n::tr("settings.apps.browse"), [this] {
          apps::openTypePicker(m_page.dialogs, [this](const std::string& type) {
            m_host.chooseApp({}, type, StringList{type});
          });
        });
        browse->setTabFocusKey("browse-types");
        section.addChild(std::move(browse));
      }
    }
  }

  void SettingControls::addSettingRows(Flex& rows, const std::vector<const Setting*>& fields) {
    for (std::span rest(fields); !rest.empty();) {
      const auto& key = rest.front()->togglesKey;
      if (key.empty()) {
        rows.addChild(settingRow(*rest.front()));
        rest = rest.subspan(1);
        continue;
      }
      const auto end = std::ranges::find_if(rest, [&](const auto* field) { return field->togglesKey != key; });
      const auto count = static_cast<std::size_t>(end - rest.begin());
      rows.addChild(toggleRow(rest.first(count)));
      rest = rest.subspan(count);
    }
  }

  std::unique_ptr<Node> SettingControls::toggleRow(std::span<const Setting* const> fields) {
    auto block = column(Style::spaceSm);
    padRow(*block);
    const auto& key = fields.front()->togglesKey;
    block->addChild(copyBlock(i18n::tr(key + ".label"), i18n::tr(key + ".description"), Style::fontSizeBody));
    auto group = ui::row({.align = FlexAlign::Center, .wrap = true, .gap = Style::spaceXs, .fillWidth = true});
    for (const auto* field : fields) {
      auto item = button(field->title(), {}, {}, ButtonVariant::Outline, Style::controlHeightSm);
      item->setFontSize(Style::fontSizeCaption);
      item->setTooltip(field->description());
      item->setSelected(std::get<bool>(m_page.model.get(*field)));
      item->setEnabled(controlEnabled(*field));
      item->inputArea()->setTabFocusKey(field->id);
      item->setOnClick([this, field, ptr = item.get()] {
        ptr->setSelected(!ptr->selected());
        change(*field, ptr->selected());
      });
      group->addChild(std::move(item));
      markHighlight(*block, *field);
    }
    block->addChild(std::move(group));
    return block;
  }

  // Marks the row a search result opened. A neutral fill keeps its text and controls readable.
  void SettingControls::markHighlight(Flex& line, const Setting& s) {
    if (m_page.navigation.highlight() != s.id) {
      return;
    }
    line.setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
    // Follows the card's corners, 3 px inside them.
    line.setRadius(std::max(0.0F, Style::scaledRadiusLg() - 3));
    m_page.layout.highlight = &line;
  }

  std::unique_ptr<Node> SettingControls::settingRow(const Setting& s) {
    if (!m_page.model.supported(s)) {
      auto line = row(Style::spaceSm);
      padRow(*line);
      line->addChild(copyBlock(s.title(), i18n::tr("settings.controls.unsupported"), Style::fontSizeBody));
      markHighlight(*line, s);
      return line;
    }
    if (s.control == Control::Application) {
      return control(s);
    }
    if (s.control == Control::List || s.control == Control::MultiSelect) {
      auto block = column(Style::spaceSm);
      padRow(*block);
      const bool community = s.id == "theme.templates.community_ids";
      const bool enabled = controlEnabled(s);
      if (s.id != "theme.templates.builtin_ids" && !community && (s.id != kNotificationFilters || !enabled)) {
        block->addChild(settingCopy(s));
      }
      const bool home = s.id == "control_center.home_left";
      if (community) {
        m_templates.addControls(*block, s);
      } else if (!enabled || (home && !controlEnabled(setting("control_center.home_right")))) {
        if (!s.placeholder()) {
          block->addChild(
              text(i18n::tr("settings.controls.unused"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
          );
        }
      } else if (s.id == "theme.templates.builtin_ids") {
        m_templates.addBuiltinControls(*block, s, [this, &s](StringList next) { change(s, std::move(next)); });
      } else if (home) {
        m_host.addHomeLayout(*block, s);
      } else if (s.id == kNotificationFilters) {
        notifications::addControls(
            *block, m_page.dialogs, *m_page.model.state.find(s.id), [this, &s](NotificationFilters next) {
              if (controlEnabled(s)) {
                change(s, std::move(next));
              }
            }
        );
      } else if (s.id == kEnvironment) {
        environment::addControls(*block, m_page.dialogs, *m_page.model.state.find(s.id), [this, &s](VariableMap next) {
          if (controlEnabled(s)) {
            change(s, std::move(next));
          }
        });
      } else if (s.id == kAutostart) {
        startup::addControls(
            *block, std::get<StringList>(m_page.model.get(s)),
            {.icon = [this](const auto& app) { return m_host.appIcon(app, 24); },
             .pick =
                 [this, &s] {
                   startup::openAppPicker(
                       m_page.dialogs, std::get<StringList>(m_page.model.get(s)),
                       [this](const auto& app, float size) { return m_host.appIcon(app, size); },
                       [this, &s](startup::Command command) { saveStartupCommand(s, std::move(command)); }
                   );
                 },
             .edit =
                 [this, &s](startup::Command command) {
                   startup::openCommandEditor(m_page.dialogs, std::move(command), [this, &s](startup::Command edited) {
                     saveStartupCommand(s, std::move(edited));
                   });
                 },
             .change =
                 [this, &s](const StringList& next) {
                   if (controlEnabled(s)) {
                     change(s, next);
                   }
                 }}
        );
      } else if (s.control == Control::List) {
        addListEditor(*block, s);
      } else {
        block->addChild(control(s));
      }
      markHighlight(*block, s);
      return block;
    }
    const auto* form = s.widget ? m_page.dialogs.body() : nullptr;
    const float rowWidth = form ? form->width() : m_page.layout.width;
    auto line = rowWidth < 650 ? column(Style::spaceSm) : row(Style::spaceLg);
    padRow(*line);
    auto copy = settingCopy(s);
    if (rowWidth < 650) {
      copy->setFlexGrow(0);
    }
    if (s.effects & Effect::KeybindModifier) {
      const auto count = m_page.model.keybinds.overlaps(std::get<std::string>(m_page.model.get(s))).size();
      if (count) {
        copy->addChild(text(
            i18n::trp("settings.keybinds.overlap-count", static_cast<long>(count)), Style::fontSizeCaption,
            ColorRole::Primary, FontWeight::Medium, 0
        ));
      }
    }
    line->addChild(std::move(copy));
    markHighlight(*line, s);
    if (rowWidth < 650) {
      auto controls = row(Style::spaceSm);
      controls->setJustify(FlexJustify::End);
      controls->addChild(control(s));
      line->addChild(std::move(controls));
    } else {
      line->addChild(control(s));
    }
    return line;
  }

  bool SettingControls::controlEnabled(const Setting& s) const {
    if (s.placeholder()
        || !m_page.model.supported(s)
        || (s.source == ChoiceSource::GtkThemes && !m_page.config.gtkThemes().writable)
        || (s.usesDesktop() && !m_page.config.canEditDesktop())
        || (s.usesUmbriel() && !m_page.config.umbriel().writable())) {
      return false;
    }
    if (m_page.model.editingRule(s)) {
      return true;
    }
    if ((s.storage == Storage::Output && m_page.model.monitors().empty())
        || (s.source == ChoiceSource::DisplayModes && m_page.model.displayChoices(s).empty())) {
      return false;
    }
    if (pageOf(s).extra == PageExtra::DisplayMap && m_page.model.displayPreviewing()) {
      return false;
    }
    return m_page.model.isEnabled(s);
  }

  std::unique_ptr<Node> SettingControls::control(const Setting& s) {
    const Value& value = m_page.model.get(s);
    const bool active = controlEnabled(s);
    const auto* form = s.widget ? m_page.dialogs.body() : nullptr;
    const float rowWidth = form ? form->width() : m_page.layout.width;
    const auto width = m_page.model.editingRule(s) ? 310.F : std::clamp(rowWidth * .43F, 232.F, 310.F);
    switch (s.control) {
    case Control::List:
      return column(0);
    case Control::MultiSelect:
      return toggleChoices(m_page.model, s, [this, &s](StringList next) { change(s, std::move(next)); });
    case Control::Toggle: {
      if (!s.displayList.empty()) {
        return displayTargetControl(s, width, active);
      }
      auto toggle = ui::toggle({
          .checkedImmediate = std::get<bool>(value),
          .enabled = active,
          .configure = [&s](Toggle& control) { control.setTabFocusKey(s.id); },
      });
      toggle->setOnChange([this, &s, ptr = toggle.get()](bool v) {
        if (!m_page.model.set(s, v)) {
          ptr->setCheckedImmediate(std::get<bool>(m_page.model.get(s)));
          return;
        }
        m_page.config.commit(s);
        m_page.refreshActions();
        m_host.previewChanged();
      });
      return toggle;
    }
    case Control::FontFamily:
      return fontFamilyControl(m_page.dialogs, m_page.model, s, width, active, [this, &s](const Value& next) {
        change(s, next);
      });
    case Control::FontWeight: {
      auto select =
          fontWeightControl(m_page.model, s, width, active, [this, &s](const Value& next) { change(s, next); });
      select->setSize(
          selectWidth(m_page.renderer(), {std::string(select->selectedText())}, width), Style::controlHeight
      );
      return select;
    }
    case Control::Segmented:
    case Control::Choice:
      switch (s.source) {
      case ChoiceSource::GtkThemes:
      case ChoiceSource::QtWidgetStyles:
      case ChoiceSource::QtColorSchemes:
      case ChoiceSource::IconThemes:
        return themeControl(s, width, active);
      default:
        return choiceControl(s, rowWidth, width, active);
      }
    case Control::Stepper: {
      ui::StepperProps props{
          .minValue = s.minimum,
          .maxValue = s.maximum,
          .step = s.step,
          .value = std::get<int>(value),
          .enabled = active,
          .valueSuffix = s.unit,
          .height = Style::controlHeight,
          .onValueChanged =
              [this, &s](int n) {
                m_page.model.set(s, n);
                m_host.previewChanged();
                m_page.refreshActions();
              },
          .onValueCommitted = [this, &s](int) { m_page.config.commit(s); },
      };
      if (s.id == "input.cursor.size") {
        return cursors::sizeField(std::move(props), std::get<std::string>(m_page.model.get("input.cursor.theme")));
      }
      return ui::stepper(std::move(props));
    }
    case Control::Length: {
      auto controls = row(Style::spaceSm);
      const auto& spec = std::get<std::string>(value);
      const bool percent = spec.ends_with('%');
      const int n = parseLengthValue(spec).value();
      controls->addChild(
          ui::stepper({
              .minValue = 0,
              .maxValue = percent ? s.percentMaximum : s.maximum,
              .step = 1,
              .value = n,
              .enabled = active,
              .height = Style::controlHeight,
              .onValueChanged =
                  [this, &s, percent](int v) {
                    m_page.model.set(s, std::to_string(v) + (percent ? "%" : "px"));
                    m_host.previewChanged();
                    m_page.refreshActions();
                  },
              .onValueCommitted = [this, &s](int) { m_page.config.commit(s); },
          })
      );
      controls->addChild(
          ui::select({
              .options = StringList{"px", "%"},
              .selectedIndex = percent ? 1U : 0U,
              .enabled = active,
              .width = 82,
              .height = Style::controlHeight,
              .onSelectionChanged = [this, &s](std::size_t i, std::string_view) {
                const int v = parseLengthValue(std::get<std::string>(m_page.model.get(s))).value();
                change(s, std::to_string(std::min(v, i ? s.percentMaximum : s.maximum)) + (i ? "%" : "px"));
              },
          })
      );
      return controls;
    }
    case Control::OptionalStepper: {
      auto controls = row(Style::spaceSm);
      const auto n = std::get<std::optional<int>>(value);
      if (!m_page.model.ruleDraft || !n) {
        controls->addChild(
            ui::select({
                .options = StringList{i18n::tr("settings.controls.automatic"), i18n::tr("settings.controls.custom")},
                .selectedIndex = n ? 1U : 0U,
                .enabled = active,
                .width = 132,
                .height = Style::controlHeight,
                .onSelectionChanged = [this, &s](std::size_t i, std::string_view) {
                  int start = s.unit == "%" ? 50 : 12;
                  if (!s.inheritsFrom.empty()) {
                    start = std::get<std::optional<int>>(m_page.model.get(s.inheritsFrom)).value_or(start);
                  }
                  start = std::clamp(start, s.minimum, s.maximum);
                  m_page.model.set(s, i ? std::optional(start) : std::optional<int>{});
                  if (m_page.model.ruleDraft) {
                    m_page.dialogs.rebuild(s.id);
                    return;
                  }
                  m_page.config.commit(s);
                  m_page.requestBody(true);
                },
            })
        );
      }
      if (n) {
        controls->addChild(
            ui::stepper({
                .minValue = s.minimum,
                .maxValue = s.maximum,
                .step = 1,
                .value = n,
                .enabled = active,
                .valueSuffix = s.unit,
                .height = Style::controlHeight,
                .onValueChanged =
                    [this, &s](int v) {
                      m_page.model.set(s, std::optional<int>{v});
                      m_host.previewChanged();
                      m_page.refreshActions();
                    },
                .onValueCommitted = [this, &s](int) { m_page.config.commit(s); },
            })
        );
      }
      return controls;
    }
    case Control::Range: {
      std::function<void()> onCommit;
      if (s.persistent()) {
        onCommit = [this, &s] { m_page.config.commit(s); };
      }
      return sliderControl(
          m_page.model, s, active,
          [this] {
            m_host.previewChanged();
            m_page.refreshActions();
          },
          onCommit
      );
    }
    case Control::Color:
      return colorField(
          m_host.pickerDialog, s.title(), std::get<std::string>(value), width, active,
          [this, &s, current = pickerTarget(m_page.model, s)](const std::string& next) {
            if (current() && controlEnabled(s)) {
              setColor(s, next);
            }
          },
          m_page.model.editingRule(s) ? nullptr : &m_page.renderer(), s.owner == Owner::Compositor,
          !s.widget || s.widget->customColor
      );
    case Control::Scratchpad:
      return scratchpadSelect(m_page.model, std::get<std::string>(value), width, true, [this, &s](const auto& name) {
        change(s, name);
      });
    case Control::Text: {
      if (s.source == ChoiceSource::CommunityPalettes || s.source == ChoiceSource::CustomPalettes) {
        return m_palettes.field(s, std::get<std::string>(value), active, [this, &s](const std::string& name) {
          applyPicked(s, name);
        });
      }
      if (s.glyph || s.path != PathKind::None) {
        return pickerField(
            s, std::get<std::string>(value), width, active,
            [this, &s](const std::string& next) { applyPicked(s, next); },
            [this, &s] { s.glyph ? openGlyphPicker(s) : openFilePicker(s); }
        );
      }
      auto input = ui::input({
          .value = std::get<std::string>(value),
          .font = TextFont{.size = Style::fontSizeCaption},
          .passwordMode = s.widget && s.widget->secret,
          .enabled = active,
          .width = width,
          .height = Style::controlHeight,
          .configure = [&s](Input& field) { field.inputArea()->setTabFocusKey(s.id); },
      });
      if (m_page.model.editingRule(s)) {
        input->setPlaceholder(s.alwaysInRule ? i18n::tr("settings.rules.unchanged") : s.description());
        input->setClearButtonEnabled(true);
        input->setOnChange([this, &s](const std::string& text) { m_page.model.set(s, text); });
        return input;
      }
      if (s.persistent()) {
        input->setSubmitOnEnter(true);
        input->setSubmitOnFocusLoss(true);
        auto* box = input.get();
        input->setOnSubmit([this, &s, box](const std::string& text) {
          if ((s.usesDesktop() && !m_page.config.canEditDesktop())
              || text == std::get<std::string>(m_page.model.get(s))) {
            return;
          }
          if (s.id == "calendar.reminders.all_day_digest_time" && !text.empty() && !StringUtils::clockMinutes(text)) {
            box->setInvalid(true);
            m_page.toast.show(i18n::tr("settings.calendar.invalid-time"), Notice::Warning);
            return;
          }
          if (s.scratchpadName) {
            if (const auto error = m_page.model.scratchpadNameError(text)) {
              box->setInvalid(true);
              m_page.toast.show(*error, Notice::Warning);
              return;
            }
          }
          if (!m_page.model.set(s, text)) {
            box->setInvalid(true);
            return;
          }
          m_page.config.commit(s);
          m_page.refreshActions();
          m_page.requestBody(true);
        });
        input->setOnChange([box](const auto&) { box->setInvalid(false); });
        if (s.source == ChoiceSource::CursorThemes) {
          return cursors::picker(
              m_page.renderer(), std::move(input), width, m_page.requestLayout,
              [this, &s](const std::string& id) { change(s, id); }
          );
        }
        return input;
      }
      input->setOnChange([this, &s](const std::string& v) {
        m_page.model.set(s, v);
        if (s.effects & Effect::Preview) {
          m_host.previewChanged();
        }
        m_page.refreshActions();
      });
      return input;
    }
    case Control::Application: {
      const auto current = apps::current(s.association);
      auto line = row(Style::spaceMd);
      padRow(*line);
      line->setRadius(std::max(0.F, Style::scaledRadiusLg() - 3));
      auto label = text(s.title(), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
      label->setFlexGrow(1);
      label->setEllipsize(TextEllipsize::End);
      auto name = text(apps::displayName(current), Style::fontSizeBody, ColorRole::OnSurfaceVariant);
      name->setMaxWidth(width - 48);
      name->setEllipsize(TextEllipsize::End);
      auto chevron = icon("chevron-right", Style::fontSizeTitle);
      ActionOverlayOptions options{
          .style = {},
          .parts = {
              {label.get()}, {name.get(), ColorRole::OnSurfaceVariant}, {chevron.get(), ColorRole::OnSurfaceVariant}
          }
      };
      line->addChild(std::move(label));
      if (const auto* app = std::get_if<apps::Application>(&current)) {
        line->addChild(m_host.appIcon(*app, 24));
      }
      line->addChild(std::move(name));
      line->addChild(std::move(chevron));
      if (m_page.navigation.highlight() == s.id) {
        options.style.restFill = colorSpecFromRole(ColorRole::SurfaceContainerHigh);
        m_page.layout.highlight = line.get();
      }
      auto item = ui::actionItem(
          std::move(line), [this, &s] { m_host.chooseApp(s.id, s.title(), s.association); }, std::move(options)
      );
      item->setEnabled(active && !std::holds_alternative<apps::DesktopUnavailable>(current));
      item->setTabFocusKey(s.id);
      return item;
    }
    }
    return {};
  }

  std::unique_ptr<Node> SettingControls::themeControl(const Setting& s, float width, bool active) {
    const auto& id = std::get<std::string>(m_page.model.get(s));
    auto apply = [this, &s](const std::string& next) { change(s, next); };
    if (s.source == ChoiceSource::QtWidgetStyles || s.source == ChoiceSource::QtColorSchemes) {
      const auto& catalog = m_page.config.qtColorSchemes();
      const bool style = s.source == ChoiceSource::QtWidgetStyles;
      const auto& inherited = style ? catalog.styleOverride : catalog.current;
      auto current = id.empty() ? inherited : id;
      std::map<std::string, std::string> choices;
      for (const auto& [key, name] : style ? catalog.widgetStyles : catalog.schemes) {
        if (style && StringUtils::equalsInsensitive(key, current)) {
          current = key;
        }
        addThemeChoice(choices, name, key, current, inherited);
      }
      return themeField(m_page.renderer(), choices, current, id.empty(), width, active, apply);
    }
    if (s.source == ChoiceSource::GtkThemes) {
      const auto& catalog = m_page.config.gtkThemes();
      std::map<std::string, std::string> themes;
      for (const auto& name : std::views::keys(catalog.themes)) {
        themes.emplace(name, name);
      }
      const auto& current = id.empty() ? catalog.current : id;
      return themeField(m_page.renderer(), themes, current, id.empty(), width, active, apply);
    }
    const auto& desktop = m_page.config.desktop();
    const auto current = desktop.iconTheme(m_page.model);
    auto line = row(Style::spaceMd);
    line->addChild(apps::iconThemePreview(m_page.renderer(), current, m_page.requestLayout));
    line->addChild(themeField(
        m_page.renderer(), iconThemes(id, desktop.systemIconTheme()), current, id.empty(), width, active, apply
    ));
    return line;
  }

  std::unique_ptr<Node> SettingControls::choiceControl(const Setting& s, float rowWidth, float width, bool active) {
    auto options = settingOptions(m_page.model, s, m_page.config.recordingInputs());
    if (s.control == Control::Segmented) {
      std::vector<ui::SegmentedOption> segmentOptions;
      segmentOptions.reserve(options.labels.size());
      for (const auto& label : options.labels) {
        segmentOptions.push_back({.label = label});
      }
      auto segments = ui::segmented({
          .options = std::move(segmentOptions),
          .selectedIndex = options.selected,
          .fontSize = Style::fontSizeCaption,
          .compact = true,
          .enabled = active,
          .onChange = [this, &s, choices = options.values](std::size_t i) { change(s, choices.at(i)); },
          .configure = [&s](Segmented& control) { control.focusArea()->setTabFocusKey(s.id); },
      });
      const auto size = segments->measure(m_page.renderer(), LayoutConstraints::unconstrained());
      if (size.width <= (rowWidth < 650 ? rowWidth - 48 : rowWidth * .55F)) {
        return segments;
      }
    }
    const auto fitted = m_page.model.editingRule(s) ? width : selectWidth(m_page.renderer(), options.labels, width);
    return ui::select({
        .options = std::move(options.labels),
        .selectedIndex = options.selected,
        .fontSize = Style::fontSizeCaption,
        .enabled = active,
        .width = fitted,
        .height = Style::controlHeight,
        .onSelectionChanged = [this, &s, choices = std::move(options.values)](std::size_t i, std::string_view) {
          change(s, choices.at(i));
        },
    });
  }

  std::unique_ptr<Node> SettingControls::displayTargetControl(const Setting& s, float width, bool active) {
    // In DisplayTarget order.
    StringList labels{
        i18n::tr("settings.displays.show-on.all"), i18n::tr("settings.displays.show-on.active"),
        i18n::tr("settings.displays.show-on.selected")
    };
    const auto fitted = selectWidth(m_page.renderer(), labels, width);
    return ui::select({
        .options = std::move(labels),
        .selectedIndex = static_cast<std::size_t>(m_page.model.displayTarget(s)),
        .fontSize = Style::fontSizeCaption,
        .enabled = active,
        .width = fitted,
        .height = Style::controlHeight,
        .onSelectionChanged = [this, &s](std::size_t i, std::string_view) {
          if (!m_page.config.canEditDesktop() || !m_page.model.setDisplayTarget(s, static_cast<DisplayTarget>(i))) {
            m_page.requestBody(true);
            m_page.toast.show(i18n::tr("settings.controls.unavailable"), Notice::Warning);
            return;
          }
          m_page.config.commit(s);
          m_page.refreshActions();
        },
    });
  }

  void SettingControls::addListEditor(Flex& content, const Setting& s) {
    auto current = std::get<StringList>(m_page.model.get(s));
    std::vector<ListEditorOption> options;
    if (s.source == ChoiceSource::Applications) {
      for (const auto& app : desktopEntries()) {
        if (!app.hidden && !app.noDisplay && !app.id.empty()) {
          options.push_back({app.id, app.name, "apps"});
        }
      }
      std::ranges::sort(options, {}, &ListEditorOption::label);
    }
    for (std::size_t i = 0; i < s.choices.size(); ++i) {
      const auto& option = s.choices[i];
      options.push_back({option, s.widget ? s.widget->labels[i] : optionLabel(option), ""});
    }
    if (s.source == ChoiceSource::Outputs) {
      for (const auto& name : m_page.model.outputNames()) {
        if (!std::ranges::contains(s.choices, name)) {
          options.push_back({name, name, ""});
        }
      }
    }
    const auto refresh = [this, &s] {
      if (m_page.model.editingRule(s)) {
        m_page.dialogs.rebuild(s.id);
      } else {
        m_page.requestBody(true);
      }
    };
    auto editor = std::make_unique<ListEditor>();
    editor->setAddLabel(
        s.source == ChoiceSource::Applications ? i18n::tr("settings.controls.add-app")
                                               : i18n::tr("settings.controls.add-item")
    );
    editor->setAddPlaceholder(i18n::tr("settings.controls.add-item"));
    if (!s.choices.empty() && s.source != ChoiceSource::Outputs) {
      editor->setMaxItems(s.choices.size());
    }
    editor->setSuggestedOptions(options);
    editor->setDragTooltip(i18n::tr("settings.controls.reorder"));
    wireListEditor(*editor, current, [this, &s, refresh](const auto& values) {
      if (m_page.model.set(s, values)) {
        m_page.config.commit(s);
      } else {
        m_page.toast.show(i18n::tr("settings.controls.unavailable"), Notice::Warning);
      }
      refresh();
    });
    editor->setOnAddPickerRequested([this, refresh, id = s.id] {
      m_listPicker = id;
      m_newListItem.clear();
      refresh();
    });
    content.addChild(std::move(editor));
    if (m_listPicker == s.id && !options.empty()) {
      auto picker = row(Style::spaceSm);
      std::vector<std::string> names, ids;
      for (const auto& opt : options) {
        if (!std::ranges::contains(current, opt.value)) {
          names.push_back(opt.label);
          ids.push_back(opt.value);
        }
      }
      if (ids.empty()) {
        return;
      }
      if (!std::ranges::contains(ids, m_newListItem)) {
        m_newListItem = ids.front();
      }
      picker->addChild(
          ui::select({
              .options = std::move(names),
              .selectedIndex =
                  static_cast<std::size_t>(std::distance(ids.begin(), std::ranges::find(ids, m_newListItem))),
              .width = 280,
              .height = Style::controlHeight,
              .flexGrow = 1,
              .onSelectionChanged = [this, ids](std::size_t i, std::string_view) { m_newListItem = ids.at(i); },
          })
      );
      picker->addChild(button(
          i18n::tr("common.add"), "plus",
          [this, &s, refresh] {
            auto values = std::get<StringList>(m_page.model.get(s));
            values.push_back(m_newListItem);
            if (m_page.model.set(s, values)) {
              m_page.config.commit(s);
            } else {
              m_page.toast.show(i18n::tr("settings.controls.unavailable"), Notice::Warning);
            }
            m_listPicker.clear();
            refresh();
          },
          ButtonVariant::Primary, Style::controlHeight
      ));
      picker->addChild(button(
          i18n::tr("common.cancel"), "x",
          [this, refresh] {
            m_listPicker.clear();
            refresh();
          },
          ButtonVariant::Ghost, Style::controlHeight
      ));
      content.addChild(std::move(picker));
    }
  }

  void SettingControls::closeListPicker(std::string_view field) {
    if (field.empty() || m_listPicker == field) {
      m_listPicker.clear();
    }
  }

  void SettingControls::change(const Setting& s, const Value& value) {
    if ((s.usesDesktop() && !m_page.config.canEditDesktop()) || (s.persistent() && m_page.model.get(s) == value)) {
      m_page.requestBody(true);
      return;
    }
    if (!m_page.model.set(s, value)) {
      m_page.requestBody(true);
      m_page.toast.show(i18n::tr("settings.controls.unavailable"), Notice::Warning);
      return;
    }
    if (m_page.model.editingRule(s)) {
      if (m_page.model.get(s) != value) {
        m_page.dialogs.rebuild(s.id);
      }
      return;
    }
    m_page.config.commit(s);
    m_page.refreshActions();
    if (s.effects & Effect::KeybindModifier) {
      const auto count = m_page.model.keybinds.overlaps(std::get<std::string>(m_page.model.get(s))).size();
      if (count && !m_page.config.umbrielFailed()) {
        m_page.toast.show(i18n::trp("settings.keybinds.overlap-count", static_cast<long>(count)), Notice::Warning);
      }
    }
    m_host.previewChanged();
  }

  void SettingControls::refreshControl(const Setting& field) {
    if (m_page.model.editingRule(field)) {
      m_page.dialogs.rebuild(field.id);
    } else {
      m_page.requestBody(true);
    }
  }

  void SettingControls::setColor(const Setting& field, const std::string& value) {
    if (m_page.model.set(field, value) && !m_page.model.editingRule(field)) {
      m_page.config.commit(field);
    }
    refreshControl(field);
  }

  void SettingControls::saveStartupCommand(const Setting& field, startup::Command command) {
    auto commands = std::get<StringList>(m_page.model.get(field));
    if (!controlEnabled(field) || (command.index && *command.index >= commands.size())) {
      m_page.toast.show(i18n::tr("settings.controls.unavailable"), Notice::Warning);
      return;
    }
    if (command.index) {
      commands[*command.index] = std::move(command.text);
    } else {
      commands.push_back(std::move(command.text));
    }
    change(field, commands);
  }

  void SettingControls::applyPicked(const Setting& field, const std::string& value) {
    if (std::get<std::string>(m_page.model.get(field)) == value
        || (field.usesDesktop() && !controlEnabled(field))
        || !m_page.model.set(field, value)) {
      return;
    }
    if (field.usesDesktop()) {
      m_page.config.commit(field);
    }
    m_page.requestBody(true);
  }

  void SettingControls::openGlyphPicker(const Setting& field) {
    m_host.pickerDialog.open(
        GlyphRequest{
            .title = field.title(),
            .glyph = std::get<std::string>(m_page.model.get(field)),
            .apply = [this, &field, current = pickerTarget(m_page.model, field)](const std::string& glyph) {
              if (current()) {
                applyPicked(field, glyph);
              }
            },
        }
    );
  }

  void SettingControls::openFilePicker(const Setting& field, std::function<void(const std::string&)> choose) {
    m_host.releaseInput();
    m_host.fileChooser.open(
        pathChooserOptions(field, std::get<std::string>(m_page.model.get(field))),
        [this, &field, current = pickerTarget(m_page.model, field),
         choose = std::move(choose)](const FileChooser::Result& result) {
          if (!current()) {
            return;
          }
          if (result.status == FileChooser::Status::Selected) {
            if (choose) {
              choose(result.path.string());
            } else {
              applyPicked(field, result.path.string());
            }
          } else if (result.status == FileChooser::Status::Failed) {
            m_page.toast.show(i18n::tr("settings.picker.open-error"), Notice::Error);
          }
        }
    );
  }

} // namespace pollen
