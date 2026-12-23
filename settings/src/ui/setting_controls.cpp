#include "app/settings_window.h"
#include "catalog/value_codec.h"
#include "features/apps/app_dialogs.h"
#include "features/apps/startup_view.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/recording.h"
#include "render/render_context.h"
#include "ui/action_overlay.h"
#include "ui/controls/checkbox.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "ui/path_control.h"
#include "ui/style.h"
#include "ui/ui_parts.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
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

    void templateGrid(
        Flex& block, const Model& model, const Setting& field, float width,
        const std::function<void(StringList)>& change
    ) {
      const auto& selected = std::get<StringList>(model.get(field));
      const auto& catalog = model.builtinTemplates;
      if (catalog.empty()) {
        block.addChild(text(i18n::tr("settings.templates.empty"), Style::fontSizeBody, ColorRole::OnSurfaceVariant));
        return;
      }
      const auto cols = static_cast<std::size_t>(std::clamp(width / (Style::fontSizeBody * 16), 1.F, 3.F));
      for (std::size_t start = 0; start < catalog.size(); start += cols) {
        auto band = row(Style::spaceSm);
        for (std::size_t i = start; i < start + cols; ++i) {
          if (i >= catalog.size()) {
            band->addChild(ui::spacer());
            continue;
          }
          const auto& app = catalog[i];
          const bool active = std::ranges::contains(selected, app.id);
          auto tile = row(Style::spaceSm);
          tile->setFlexGrow(1);
          tile->setPadding(Style::spaceMd);
          tile->setStyleRadius(Style::radiusLg);
          auto copy = column(Style::spaceXs);
          copy->setFlexGrow(1);
          auto title = text(app.name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
          title->setEllipsize(TextEllipsize::End);
          ActionOverlayOptions options{
              .style = {.restFill = colorSpecFromRole(ColorRole::Surface)}, .parts = {{title.get()}}
          };
          copy->addChild(std::move(title));
          if (!app.outputs.empty()) {
            auto file = text(
                std::filesystem::path(app.outputs.front()).filename().string(), Style::fontSizeCaption,
                ColorRole::OnSurfaceVariant
            );
            file->setEllipsize(TextEllipsize::End);
            options.parts.push_back({file.get(), ColorRole::OnSurfaceVariant});
            copy->addChild(std::move(file));
          }
          tile->addChild(std::move(copy));
          // The entire tile is one tab stop and one click target.
          tile->addChild(
              ui::checkbox({
                  .checked = active,
                  .configure = [](Checkbox& check) {
                    check.setHitTestVisible(false);
                    check.setExcludeSubtreeFromTabOrder(true);
                  },
              })
          );
          auto card = ui::actionItem(
              std::move(tile),
              [&model, &field, id = app.id, change] {
                auto next = std::get<StringList>(model.get(field));
                if (!std::erase(next, id)) {
                  next.push_back(id);
                }
                change(std::move(next));
              },
              std::move(options)
          );
          card->setTabFocusKey(field.id + "." + app.id);
          StringList paths;
          for (const auto& output : app.outputs) {
            paths.push_back(FileUtils::xdgPathForDisplay(FileUtils::expandXdgBaseDir(output)));
          }
          card->setTooltip(StringUtils::join(paths, "\n"));
          band->addChild(std::move(card));
        }
        block.addChild(std::move(band));
      }
    }

    std::unique_ptr<Flex> settingCopy(const Setting& s) {
      auto copy = copyBlock(s.title(), s.description(), Style::fontSizeBody);
      if (s.placeholder()) {
        copy->addChild(text(i18n::tr("settings.controls.placeholder"), Style::fontSizeCaption, ColorRole::Primary));
      }
      return copy;
    }

    // Fits the widest option so the trigger keeps its size when the selection changes.
    float selectWidth(Renderer& renderer, const StringList& labels, float maximum, float leading = 0) {
      constexpr float chrome = 2 * Style::spaceMd + Style::controlHeight / 2; // Padding, chevron and its gap.
      float widest = 0;
      for (const auto& label : labels) {
        const auto probe = text(label, Style::fontSizeCaption);
        probe->measure(renderer);
        widest = std::max(widest, probe->width());
      }
      return std::clamp(std::ceil(widest) + chrome + leading, 160.F, maximum);
    }
  } // namespace

  void SettingsWindow::addSections(Flex& content, const std::vector<const Setting*>& all, bool nested) {
    std::vector<std::vector<const Setting*>> groups;
    for (const auto* field : all) {
      if (field->id != m_navigation.highlight() && !m_model.isVisible(*field)) {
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
        m_widgets.addWidgetSections(content, m_contentWidth);
        continue;
      }
      std::string title;
      const auto& group = rows.front()->group;
      if (group == "selected-display" || group == "per-monitor-setup") {
        const auto index = group == "selected-display" ? m_model.selectedDisplay() : m_model.workspaceOutput();
        title = i18n::tr("settings.displays.settings-for", "name", m_model.monitors().at(index).name);
      } else if (groups.size() > 1 || group == "workspace-behavior") {
        title = i18n::tr("settings.navigation.groups." + group);
      }
      auto& section = nested ? subgroup(content, title) : optionGroup(content, title);
      addSettingRows(section, rows);
      if (group == "file-type-associations") {
        auto browse = linkRow(icon("search"), i18n::tr("settings.apps.browse"), [this] {
          apps::openTypePicker(m_dialogs, [this](const std::string& type) {
            beginAppPicker({}, type, StringList{type});
          });
        });
        browse->setTabFocusKey("browse-types");
        section.addChild(std::move(browse));
      }
    }
  }

  void SettingsWindow::addSettingRows(Flex& rows, const std::vector<const Setting*>& fields) {
    for (const auto* field : fields) {
      rows.addChild(settingRow(*field));
    }
  }

  // Marks the row a search result opened. A neutral fill keeps its text and controls readable.
  void SettingsWindow::markHighlight(Flex& line, const Setting& s) {
    if (m_navigation.highlight() != s.id) {
      return;
    }
    line.setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
    // Follows the card's corners, 3 px inside them.
    line.setRadius(std::max(0.0F, Style::scaledRadiusLg() - 3));
    m_highlightNode = &line;
  }

  std::unique_ptr<Node> SettingsWindow::settingRow(const Setting& s) {
    if (!m_model.supported(s)) {
      auto line = row(Style::spaceSm);
      line->setPadding(Style::spaceMd);
      line->addChild(copyBlock(s.title(), i18n::tr("settings.controls.unsupported"), Style::fontSizeBody));
      markHighlight(*line, s);
      return line;
    }
    if (s.control == Control::Application) {
      return control(s);
    }
    if (s.control == Control::List || s.control == Control::MultiSelect) {
      auto block = column(Style::spaceSm);
      block->setPadding(Style::spaceMd);
      if (s.id != "theme.templates.builtin_ids") {
        block->addChild(settingCopy(s));
      }
      const bool home = s.id == "control_center.home_left";
      if (!controlEnabled(s) || (home && !controlEnabled(setting("control_center.home_right")))) {
        if (!s.placeholder()) {
          block->addChild(
              text(i18n::tr("settings.controls.unused"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
          );
        }
      } else if (s.id == "theme.templates.builtin_ids") {
        templateGrid(
            *block, m_model, s, m_contentWidth - 2 * (Style::spaceMd + Style::spaceXs),
            [this, &s](StringList next) { change(s, std::move(next)); }
        );
      } else if (s.id == "theme.templates.community_ids") {
        // Only built-ins have output metadata. Do not offer blind opt-in by ID.
        for (const auto& id : std::get<StringList>(m_model.get(s))) {
          block->addChild(text(id));
        }
      } else if (home) {
        addHomeLayout(*block, s);
      } else if (s.id == kAutostart) {
        startup::addControls(
            *block, std::get<StringList>(m_model.get(s)),
            {.icon = [this](const auto& app) { return appIcon(app, 24); },
             .pick =
                 [this, &s] {
                   startup::openAppPicker(
                       m_dialogs, std::get<StringList>(m_model.get(s)),
                       [this](const auto& app, float size) { return appIcon(app, size); },
                       [this, &s](startup::Command command) { saveStartupCommand(s, std::move(command)); }
                   );
                 },
             .edit =
                 [this, &s](startup::Command command) {
                   startup::openCommandEditor(m_dialogs, std::move(command), [this, &s](startup::Command edited) {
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
        m_widgets.addListEditor(*block, s);
      } else {
        block->addChild(control(s));
      }
      markHighlight(*block, s);
      return block;
    }
    const auto* form = s.storage == Storage::Widget ? m_dialogs.body() : nullptr;
    const float rowWidth = form ? form->width() : m_contentWidth;
    auto line = rowWidth < 650 ? column(Style::spaceSm) : row(Style::spaceLg);
    line->setPadding(Style::spaceMd, Style::spaceMd);
    line->setMinHeight(64);
    auto copy = settingCopy(s);
    if (rowWidth < 650) {
      copy->setFlexGrow(0);
    }
    if (s.surface() && !m_model.monitorScope().empty() && !m_model.inherited(s)) {
      auto status = row(Style::spaceXs);
      status->addChild(text(
          i18n::tr("settings.controls.only-on-display", "name", m_model.monitorScope()), Style::fontSizeCaption,
          ColorRole::Primary
      ));
      auto useShared = button(
          i18n::tr("settings.controls.use-shared"), "refresh",
          [this, &s] {
            if (!m_config.canEditDesktop()) {
              return;
            }
            m_model.resetInherited(s);
            commitSetting(s);
          },
          ButtonVariant::Ghost, 24
      );
      useShared->setEnabled(m_config.canEditDesktop() && m_model.canResetInherited(s));
      status->addChild(std::move(useShared));
      copy->addChild(std::move(status));
    }
    if (s.effects & Effect::KeybindModifier) {
      const auto count = m_model.keybinds.overlaps(std::get<std::string>(m_model.get(s))).size();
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

  bool SettingsWindow::controlEnabled(const Setting& s) const {
    if (s.placeholder()
        || !m_model.supported(s)
        || (s.usesDesktop() && !m_config.canEditDesktop())
        || (s.usesUmbriel() && !m_config.umbriel().writable())) {
      return false;
    }
    if (m_model.editingRule(s)) {
      return true;
    }
    if (s.storage == Storage::Output && m_model.monitors().empty()) {
      return false;
    }
    if (s.source == ChoiceSource::DisplayModes && m_model.displayChoices(s).empty()) {
      return false;
    }
    if (pageOf(s).extra == PageExtra::DisplayMap && m_model.displayPreviewing()) {
      return false;
    }
    return m_model.isEnabled(s);
  }

  std::unique_ptr<Node> SettingsWindow::control(const Setting& s) {
    const Value& value = m_model.get(s);
    const bool active = controlEnabled(s);
    const auto* form = s.storage == Storage::Widget ? m_dialogs.body() : nullptr;
    const float rowWidth = form ? form->width() : m_contentWidth;
    const auto width = m_model.editingRule(s) ? 310.F : std::clamp(rowWidth * .43F, 232.F, 310.F);
    switch (s.control) {
    case Control::List:
      return column(0);
    case Control::MultiSelect:
      return toggleChoices(m_model, s, [this, &s](StringList next) { change(s, std::move(next)); });
    case Control::Toggle: {
      auto toggle = ui::toggle({
          .checkedImmediate = std::get<bool>(value),
          .enabled = active,
          .configure = [&s](Toggle& control) { control.setTabFocusKey(s.id); },
      });
      toggle->setOnChange([this, &s, ptr = toggle.get()](bool v) {
        if (!m_model.set(s, v)) {
          ptr->setCheckedImmediate(std::get<bool>(m_model.get(s)));
          return;
        }
        commitSetting(s);
        feedback();
        m_previewDirty = true;
      });
      return toggle;
    }
    case Control::FontFamily:
    case Control::FontWeight: {
      auto select = fontControl(m_model, s, width, active, [this, &s](const Value& next) { change(s, next); });
      // Fits only the current choice: there can be hundreds of fonts, and the menu grows to fit them.
      select->setSize(
          selectWidth(m_surface.renderTarget().renderer(), {std::string(select->selectedText())}, width),
          Style::controlHeight
      );
      return select;
    }
    case Control::Segmented:
    case Control::Choice: {
      auto choices = s.source == ChoiceSource::DisplayModes ? m_model.displayChoices(s)
          : s.source == ChoiceSource::Palettes              ? m_model.palettes
                                                            : s.choices;
      if (s.source == ChoiceSource::AnimationCurves) {
        for (const auto& name : m_model.animationCurves) {
          if (!std::ranges::contains(choices, name)) {
            choices.push_back(name);
          }
        }
      }
      if (m_model.editingRule(s) && !s.alwaysInRule && (choices.front() == "Any" || choices.front() == "Inherit")) {
        choices.erase(choices.begin());
      }
      if (s.source == ChoiceSource::RecordingInputs) {
        for (const auto& name : std::views::keys(m_config.recordingInputs())) {
          choices.push_back(name);
        }
      }
      if (s.source == ChoiceSource::Outputs) {
        for (auto& name : m_model.outputNames()) {
          choices.push_back(std::move(name));
        }
      }
      std::string_view current = std::get<std::string>(value);
      if (s.source == ChoiceSource::RecordingVideoCodecs) {
        namespace rec = desktop::ipc::recording;
        const auto& format =
            std::get<std::string>(m_model.get(std::string("shell.") + rec::section + "." + rec::container));
        std::erase_if(choices, [&](const auto& codec) { return !rec::supportsVideoCodec(format, codec); });
        if (!rec::supportsVideoCodec(format, current)) {
          current = std::get<std::string>(s.initial);
        }
      }
      if (!std::ranges::contains(choices, current)) {
        choices.emplace_back(current);
      }
      const auto index = static_cast<std::size_t>(std::ranges::find(choices, current) - choices.begin());
      StringList labels;
      switch (s.source) {
      case ChoiceSource::Languages:
        for (const auto& lang : s.choices) {
          labels.push_back(
              lang.empty() ? i18n::tr("settings.options.system-language") : i18n::tr("settings.languages." + lang)
          );
        }
        break;
      case ChoiceSource::RecordingInputs:
        for (const auto& name : choices) {
          if (name.empty()) {
            labels.push_back(i18n::tr("settings.options.system-default"));
          } else if (auto it = m_config.recordingInputs().find(name); it != m_config.recordingInputs().end()) {
            labels.push_back(it->second);
          } else {
            labels.push_back(i18n::tr("settings.options.recording-unavailable") + " · " + name);
          }
        }
        break;
      case ChoiceSource::SoundThemes:
        for (const auto& id : s.choices) {
          labels.push_back(soundThemes().at(id));
        }
        break;
      case ChoiceSource::IconThemes:
        for (const auto& id : s.choices) {
          labels.push_back(id.empty() ? i18n::tr("settings.options.default") : iconThemes().at(id));
        }
        break;
      case ChoiceSource::Palettes:
      case ChoiceSource::Verbatim:
        labels = choices;
        break;
      default:
        if (s.choiceLabelKeys.empty()) {
          labels = optionLabels(choices);
        } else {
          for (const auto& choice : choices) {
            const auto i = static_cast<std::size_t>(std::ranges::find(s.choices, choice) - s.choices.begin());
            labels.push_back(i18n::tr(s.choiceLabelKeys.at(i)));
          }
        }
      }
      if (s.alwaysInRule && choices.front() == "Inherit") {
        labels.front() = i18n::tr("settings.rules.unchanged");
      }
      if (s.effects & Effect::KeybindModifier) {
        for (std::size_t i = 0; i < choices.size(); ++i) {
          const auto count = m_model.keybinds.overlaps(choices[i]).size();
          if (count) {
            labels[i] += " · " + i18n::trp("settings.keybinds.overlap-option", static_cast<long>(count));
          }
        }
      }
      if (s.control == Control::Segmented) {
        std::vector<ui::SegmentedOption> options;
        options.reserve(labels.size());
        for (const auto& label : labels) {
          options.push_back({.label = label});
        }
        auto segments = ui::segmented({
            .options = std::move(options),
            .selectedIndex = index,
            .fontSize = Style::fontSizeCaption,
            .compact = true,
            .enabled = active,
            .onChange = [this, &s, choices](std::size_t i) { change(s, choices.at(i)); },
            .configure = [&s](Segmented& control) { control.focusArea()->setTabFocusKey(s.id); },
        });
        const auto size = segments->measure(m_surface.renderTarget().renderer(), LayoutConstraints::unconstrained());
        if (size.width <= (rowWidth < 650 ? rowWidth - 48 : rowWidth * .55F)) {
          return segments;
        }
      }
      const auto fitted =
          m_model.editingRule(s) ? width : selectWidth(m_surface.renderTarget().renderer(), labels, width);
      return ui::select({
          .options = std::move(labels),
          .selectedIndex = index,
          .fontSize = Style::fontSizeCaption,
          .enabled = active,
          .width = fitted,
          .height = Style::controlHeight,
          .onSelectionChanged = [this, &s, choices = std::move(choices)](std::size_t i, std::string_view) {
            change(s, choices.at(i));
          },
      });
    }
    case Control::Stepper:
      return ui::stepper({
          .minValue = s.minimum,
          .maxValue = s.maximum,
          .step = s.step,
          .value = std::get<int>(value),
          .enabled = active,
          .valueSuffix = s.unit,
          .height = Style::controlHeight,
          .onValueChanged =
              [this, &s](int n) {
                m_model.set(s, n);
                m_previewDirty = true;
                feedback();
              },
          .onValueCommitted = [this, &s](int) { commitSetting(s); },
      });
    case Control::Length: {
      auto controls = row(Style::spaceSm);
      const auto& spec = std::get<std::string>(value);
      const bool percent = spec.ends_with('%');
      const int n = parseLengthValue(spec).value();
      controls->addChild(
          ui::stepper({
              .minValue = 0,
              .maxValue = percent ? 49 : s.maximum,
              .step = 1,
              .value = n,
              .enabled = active,
              .height = Style::controlHeight,
              .onValueChanged =
                  [this, &s, percent](int v) {
                    m_model.set(s, std::to_string(v) + (percent ? "%" : "px"));
                    m_previewDirty = true;
                    feedback();
                  },
              .onValueCommitted = [this, &s](int) { commitSetting(s); },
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
                const int v = parseLengthValue(std::get<std::string>(m_model.get(s))).value();
                change(s, std::to_string(std::min(v, i ? 49 : s.maximum)) + (i ? "%" : "px"));
              },
          })
      );
      return controls;
    }
    case Control::OptionalStepper: {
      auto controls = row(Style::spaceSm);
      const auto n = std::get<std::optional<int>>(value);
      if (!m_model.ruleDraft || !n) {
        controls->addChild(
            ui::select({
                .options = StringList{i18n::tr("settings.controls.automatic"), i18n::tr("settings.controls.custom")},
                .selectedIndex = n ? 1U : 0U,
                .enabled = active,
                .width = 132,
                .height = Style::controlHeight,
                .onSelectionChanged = [this, &s](std::size_t i, std::string_view) {
                  m_model.set(s, i ? std::optional<int>(std::clamp(12, s.minimum, s.maximum)) : std::optional<int>{});
                  if (m_model.ruleDraft) {
                    m_dialogs.rebuild(s.id);
                    return;
                  }
                  commitSetting(s);
                  requestBody(true);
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
                      m_model.set(s, std::optional<int>{v});
                      m_previewDirty = true;
                      feedback();
                    },
                .onValueCommitted = [this, &s](int) { commitSetting(s); },
            })
        );
      }
      return controls;
    }
    case Control::Range: {
      std::function<void()> onCommit;
      if (s.persistent()) {
        onCommit = [this, &s] { commitSetting(s); };
      }
      return sliderControl(
          m_model, s, active,
          [this] {
            m_previewDirty = true;
            feedback();
          },
          onCommit
      );
    }
    case Control::Color: {
      const auto& current = std::get<std::string>(value);
      std::vector<std::string> labels{i18n::tr("settings.controls.default-color")}, tokens{""};
      std::vector<ColorSpec> indicators{clearColorSpec()};
      Color start = palette.primary; // Where the custom color dialog opens.
      if (current.starts_with('#') && tryParseHexColor(current, start)) {
        labels.push_back(current);
        tokens.push_back(current);
        indicators.push_back(fixedColorSpec(start));
      }
      // Ahead of the palette colors, so it shows without scrolling.
      const auto custom = tokens.size();
      labels.push_back(i18n::tr("settings.controls.custom-color"));
      tokens.emplace_back("custom");
      indicators.push_back(clearColorSpec());
      for (const auto& role : kColorRoleTokens) {
        labels.push_back(i18n::tr("settings.controls.colors." + i18n::keySegment(role.token)));
        tokens.emplace_back(
            s.owner == Owner::Compositor ? formatRgbaHex(resolveColorSpec(colorSpecFromRole(role.role)))
                                         : std::string(role.token)
        );
        indicators.push_back(colorSpecFromRole(role.role));
      }
      const auto it = std::ranges::find(tokens, current);
      const auto selected = it == tokens.end() ? 0 : static_cast<std::size_t>(it - tokens.begin());
      if (selected > custom) {
        start = resolveColorSpec(indicators[selected]);
      }
      const auto fitted = m_model.editingRule(s)
          ? width
          : selectWidth(m_surface.renderTarget().renderer(), labels, width, Style::fontSizeCaption + Style::spaceSm);
      return ui::select({
          .options = std::move(labels),
          .selectedIndex = selected,
          .fontSize = Style::fontSizeCaption,
          .optionIndicators = std::move(indicators),
          .enabled = active,
          .width = fitted,
          .height = Style::controlHeight,
          .onSelectionChanged = [this, &s, tokens, custom, start](std::size_t i, std::string_view) {
            if (i != custom) {
              setColor(s, tokens[i]);
              return;
            }
            // Put the saved choice back in the dropdown; only Apply changes it.
            refreshControl(s);
            m_colorDialog.open(
                {.title = s.title(), .color = start, .alpha = true, .apply = [this, &s](const Color& color) {
                   // The backend can go away while the dialog is open.
                   if (controlEnabled(s)) {
                     setColor(s, color.a < 1 ? formatRgbaHex(color) : formatRgbHex(color));
                   }
                 }}
            );
          },
      });
    }
    case Control::Scratchpad:
      return scratchpadSelect(std::get<std::string>(value), width, true, [this, &s](const auto& name) {
        change(s, name);
      });
    case Control::Text: {
      if (s.path != PathKind::None) {
        return pathControl(
            s, std::get<std::string>(value), width, active,
            [this, &s](const std::string& path) {
              if (std::get<std::string>(m_model.get(s)) != path) {
                applyPath(s, path);
              }
            },
            [this, &s] { openFilePicker(s); }
        );
      }
      auto input = ui::input({
          .value = std::get<std::string>(value),
          .font = TextFont{.size = Style::fontSizeCaption},
          .enabled = active,
          .width = width,
          .height = Style::controlHeight,
          .configure = [&s](Input& field) { field.inputArea()->setTabFocusKey(s.id); },
      });
      if (m_model.editingRule(s)) {
        input->setPlaceholder(s.alwaysInRule ? i18n::tr("settings.rules.unchanged") : s.description());
        input->setClearButtonEnabled(true);
        input->setOnChange([this, &s](const std::string& text) { m_model.set(s, text); });
        return input;
      }
      if (s.persistent()) {
        input->setSubmitOnEnter(true);
        input->setSubmitOnFocusLoss(true);
        auto* box = input.get();
        input->setOnSubmit([this, &s, box](const std::string& text) {
          if ((s.usesDesktop() && !m_config.canEditDesktop()) || text == std::get<std::string>(m_model.get(s))) {
            return;
          }
          if (s.id == "calendar.reminders.all_day_digest_time" && !text.empty() && !StringUtils::clockMinutes(text)) {
            box->setInvalid(true);
            feedback(i18n::tr("settings.calendar.invalid-time"), Notice::Warning);
            return;
          }
          if (s.scratchpadName) {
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
        if (s.effects & Effect::Preview) {
          m_previewDirty = true;
        }
        feedback();
      });
      return input;
    }
    case Control::Application: {
      const auto current = apps::current(s.association);
      auto line = row(Style::spaceMd);
      line->setPadding(Style::spaceMd);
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
        line->addChild(appIcon(*app, 24));
      }
      line->addChild(std::move(name));
      line->addChild(std::move(chevron));
      if (m_navigation.highlight() == s.id) {
        options.style.restFill = colorSpecFromRole(ColorRole::SurfaceContainerHigh);
        m_highlightNode = line.get();
      }
      auto item = ui::actionItem(
          std::move(line), [this, &s] { beginAppPicker(s.id, s.title(), s.association); }, std::move(options)
      );
      item->setEnabled(active && !std::holds_alternative<apps::DesktopUnavailable>(current));
      item->setTabFocusKey(s.id);
      return item;
    }
    }
    return {};
  }

  void SettingsWindow::change(const Setting& s, const Value& value) {
    if ((s.usesDesktop() && !m_config.canEditDesktop()) || (s.persistent() && m_model.get(s) == value)) {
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
        m_dialogs.rebuild(s.id);
      }
      return;
    }
    commitSetting(s);
    feedback();
    if (s.effects & Effect::KeybindModifier) {
      const auto count = m_model.keybinds.overlaps(std::get<std::string>(m_model.get(s))).size();
      if (count && !m_config.umbrielFailed()) {
        feedback(i18n::trp("settings.keybinds.overlap-count", static_cast<long>(count)), Notice::Warning);
      }
    }
    m_previewDirty = true;
  }

  void SettingsWindow::refreshControl(const Setting& field) {
    if (m_model.editingRule(field)) {
      m_dialogs.rebuild(field.id);
    } else {
      requestBody(true);
    }
  }

  void SettingsWindow::setColor(const Setting& field, const std::string& value) {
    if (m_model.set(field, value) && !m_model.editingRule(field)) {
      commitSetting(field);
    }
    refreshControl(field);
  }

  void SettingsWindow::saveStartupCommand(const Setting& field, startup::Command command) {
    auto commands = std::get<StringList>(m_model.get(field));
    if (!controlEnabled(field) || (command.index && *command.index >= commands.size())) {
      feedback(i18n::tr("settings.controls.unavailable"), Notice::Warning);
      return;
    }
    if (command.index) {
      commands[*command.index] = std::move(command.text);
    } else {
      commands.push_back(std::move(command.text));
    }
    change(field, commands);
  }

  void SettingsWindow::applyPath(const Setting& field, const std::string& path) {
    if ((field.usesDesktop() && !controlEnabled(field)) || !m_model.set(field, path)) {
      return;
    }
    if (field.usesDesktop()) {
      commitSetting(field);
    }
    requestBody(true);
  }

  void SettingsWindow::openFilePicker(const Setting& field, std::function<void(const std::string&)> choose) {
    m_dropdown.closeSelectDropdown();
    m_dispatcher.setFocus(nullptr);
    m_fileChooser.open(
        pathChooserOptions(field, std::get<std::string>(m_model.get(field))),
        [this, &field, widget = m_model.selectedWidget(),
         choose = std::move(choose)](const FileChooser::Result& result) {
          if (field.storage == Storage::Widget && widget != m_model.selectedWidget()) {
            return;
          }
          if (result.status == FileChooser::Status::Selected) {
            if (choose) {
              choose(result.path.string());
            } else {
              applyPath(field, result.path.string());
            }
          } else if (result.status == FileChooser::Status::Failed) {
            feedback(i18n::tr("settings.picker.open-error"), Notice::Error);
          }
        }
    );
  }

} // namespace pollen
