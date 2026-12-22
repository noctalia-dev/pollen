#include "app/settings_window.h"
#include "catalog/value_codec.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "ui/action_overlay.h"
#include "ui/controls/checkbox.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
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

  void SettingsWindow::addSections(Flex& content, const std::vector<const Setting*>& all) {
    std::vector<std::vector<const Setting*>> groups;
    for (const auto* field : all) {
      if (field->id != m_highlight && !m_model.isVisible(*field)) {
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
      if (rows.front()->group == "selected-display") {
        title =
            i18n::tr("settings.displays.settings-for", "name", m_model.monitors().at(m_model.selectedDisplay()).name);
      } else if (groups.size() > 1) {
        title = i18n::tr("settings.navigation.groups." + rows.front()->group);
      }
      addSettingRows(optionGroup(content, title), rows);
    }
  }

  void SettingsWindow::addSettingRows(Flex& rows, const std::vector<const Setting*>& fields) {
    for (const auto* field : fields) {
      rows.addChild(settingRow(*field));
    }
  }

  // Marks the row a search result opened. A neutral fill keeps its text and controls readable.
  void SettingsWindow::markHighlight(Flex& line, const Setting& s) {
    if (m_highlight != s.id) {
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
      return line;
    }
    if (s.control == Control::List || s.control == Control::MultiSelect) {
      auto block = column(Style::spaceSm);
      block->setPadding(Style::spaceMd);
      if (s.id != "theme.templates.builtin_ids") {
        block->addChild(settingCopy(s));
      }
      if (!controlEnabled(s)) {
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
      } else if (s.control == Control::List) {
        m_widgets.addListEditor(*block, s);
      } else {
        block->addChild(control(s));
      }
      markHighlight(*block, s);
      return block;
    }
    const float rowWidth = s.storage == Storage::Widget && m_pickerResults ? m_pickerResults->width() : m_contentWidth;
    auto line = rowWidth < 650 ? column(Style::spaceSm) : row(Style::spaceLg);
    line->setPadding(Style::spaceMd, Style::spaceMd);
    line->setMinHeight(64);
    auto copy = settingCopy(s);
    if (rowWidth < 650) {
      copy->setFlexGrow(0);
    }
    if (s.surface() && !m_model.monitorScope().empty()) {
      auto status = row(Style::spaceXs);
      status->addChild(
          icon(m_model.inherited(s) ? "link" : "edit", Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
      );
      status->addChild(text(
          m_model.inherited(s) ? i18n::tr("settings.controls.inherited") : i18n::tr("settings.controls.overridden"),
          Style::fontSizeCaption, ColorRole::OnSurfaceVariant
      ));
      if (!m_model.inherited(s)) {
        auto inherit = button(
            i18n::tr("settings.controls.inherit"), "refresh",
            [this, &s] {
              if (!canEditDesktop()) {
                return;
              }
              m_model.resetInherited(s);
              commitSetting(s);
            },
            ButtonVariant::Ghost, 24
        );
        inherit->setEnabled(canEditDesktop() && m_model.canResetInherited(s));
        status->addChild(std::move(inherit));
      }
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
        || (s.usesDesktop() && !canEditDesktop())
        || (s.usesUmbriel() && !m_umbriel.writable())) {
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
    const float rowWidth = s.storage == Storage::Widget && m_pickerResults ? m_pickerResults->width() : m_contentWidth;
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
      if (s.source == ChoiceSource::Outputs) {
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
      switch (s.source) {
      case ChoiceSource::Languages:
        for (const auto& lang : s.choices) {
          labels.push_back(
              lang.empty() ? i18n::tr("settings.options.system-language") : i18n::tr("settings.languages." + lang)
          );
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
          .width = std::min(186.F, width),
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
              .width = 160,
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
                    m_pickerFocus = s.id;
                    m_pickerDirty = true;
                    m_surface.requestLayout();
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
                .width = 148,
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
      auto controls = column(Style::spaceSm);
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
      auto it = std::ranges::find(tokens, current);
      const auto fitted = m_model.editingRule(s)
          ? width
          : selectWidth(m_surface.renderTarget().renderer(), labels, width, Style::fontSizeCaption + Style::spaceSm);
      controls->setSize(fitted, 0);
      controls->addChild(
          ui::select({
              .options = std::move(labels),
              .selectedIndex = custom  ? tokens.size() - 1
                  : it == tokens.end() ? 0
                                       : static_cast<std::size_t>(std::distance(tokens.begin(), it)),
              .fontSize = Style::fontSizeCaption,
              .optionIndicators = std::move(indicators),
              .enabled = active,
              .width = fitted,
              .height = Style::controlHeight,
              .onSelectionChanged = [this, &s, tokens](std::size_t i, std::string_view) {
                const auto& token = tokens.at(i);
                m_model.set(s, token == "custom" ? formatRgbHex(palette.primary) : token);
                if (m_model.editingRule(s)) {
                  m_rules.refresh(s.id);
                  return;
                }
                commitSetting(s);
                requestBody(true);
              },
          })
      );
      if (custom) {
        auto input = ui::input({
            .value = current,
            .placeholder = "#RRGGBB",
            .fontSize = Style::fontSizeCaption,
            .enabled = active,
            .width = fitted,
            .height = Style::controlHeight,
            .submitOnFocusLoss = true,
        });
        auto* ptr = input.get();
        input->setSubmitOnEnter(true);
        input->setOnSubmit([this, &s, ptr](const std::string& v) {
          if (s.usesDesktop() && (ptr->invalid() || !canEditDesktop())) {
            return;
          }
          if (s.persistent() && v != std::get<std::string>(m_model.get(s))) {
            if (m_model.set(s, v)) {
              commitSetting(s);
              if (s.storage == Storage::Widget) {
                requestBody(true);
              }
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
          if (valid && !s.persistent()) {
            m_model.set(s, v);
            m_previewDirty = true;
            m_surface.requestLayout();
          }
        });
        controls->addChild(std::move(input));
      }
      return controls;
    }
    case Control::Scratchpad:
      return scratchpadSelect(std::get<std::string>(value), width, true, [this, &s](const auto& name) {
        change(s, name);
      });
    case Control::Text: {
      if (s.path != PathKind::None) {
        return pathControl(s, width, active);
      }
      auto input = ui::input({
          .value = std::get<std::string>(value),
          .fontSize = Style::fontSizeCaption,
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
          if ((s.usesDesktop() && !canEditDesktop()) || text == std::get<std::string>(m_model.get(s))) {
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
      const auto& app = application(std::get<std::string>(value));
      auto b = row(Style::spaceSm);
      b->setSize(width, 0);
      b->addChild(icon(app.icon, Style::fontSizeHeader * 1.1F, ColorRole::OnSurfaceVariant));
      auto name = text(app.name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium, 0);
      name->setFlexGrow(1);
      b->addChild(std::move(name));
      auto change = button(
          i18n::tr("settings.controls.change"), "chevron-right", [this, &s] { beginAppPicker(s); },
          ButtonVariant::Outline, Style::controlHeight
      );
      change->setEnabled(active);
      b->addChild(std::move(change));
      return b;
    }
    }
    return {};
  }

  void SettingsWindow::change(const Setting& s, const Value& value) {
    if ((s.usesDesktop() && !canEditDesktop()) || (s.persistent() && m_model.get(s) == value)) {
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
    if (s.effects & Effect::KeybindModifier) {
      const auto count = m_model.keybinds.overlaps(std::get<std::string>(m_model.get(s))).size();
      if (count && !m_umbrielFailure) {
        feedback(i18n::trp("settings.keybinds.overlap-count", static_cast<long>(count)), Notice::Warning);
      }
    }
    m_previewDirty = true;
  }

} // namespace pollen
