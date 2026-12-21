#include "app/settings_window.h"
#include "catalog/value_codec.h"
#include "i18n/i18n.h"
#include "render/render_context.h"
#include "ui/action_overlay.h"
#include "ui/controls/checkbox.h"
#include "ui/controls/collapsible.h"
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
        Flex& block, const Model& model, const Setting& field, float width, std::function<void(StringList)> change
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
              .style = {.restFill = colorSpecFromRole(ColorRole::Surface), .borderAtRest = true},
              .parts = {{title.get()}}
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

    struct SettingGroup {
      std::string id, title;
      std::vector<const Setting*> rows;
      const Setting* toggle = nullptr;
    };

    std::vector<SettingGroup> settingGroups(const std::vector<const Setting*>& fields, const Model& model) {
      std::vector<SettingGroup> groups;
      for (const auto* field : fields) {
        auto group = std::ranges::find(groups, field->group, &SettingGroup::id);
        if (group == groups.end()) {
          groups.push_back({field->group, i18n::tr("settings.navigation.groups." + field->group), {field}});
        } else {
          group->rows.push_back(field);
        }
      }
      if (groups.size() < 2 || pageOf(*fields.front()).extra != PageExtra::GroupedToggles) {
        return groups;
      }
      std::ranges::sort(groups, {}, &SettingGroup::title);
      for (auto& group : groups) {
        auto toggle = std::ranges::find_if(group.rows, &Setting::groupToggle);
        if (group.rows.size() > 1 && toggle != group.rows.end() && model.supported(**toggle)) {
          group.toggle = *toggle;
          group.rows.erase(toggle);
        }
      }
      return groups;
    }

  } // namespace

  void SettingsWindow::addSections(Flex& content, const std::vector<const Setting*>& all) {
    std::vector<const Setting*> fields;
    for (const auto* field : all) {
      if (field->id == m_highlight || m_model.isVisible(*field)) {
        fields.push_back(field);
      }
    }
    auto groups = settingGroups(fields, m_model);
    if (groups.empty()) {
      return;
    }
    auto stack = column(0);
    stack->setFill(colorSpecFromRole(ColorRole::SurfaceContainerLow));
    stack->setStyleRadius(10);
    stack->setPadding(Style::spaceXs);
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
    const auto key =
        fields.front()->storage == Storage::Widget ? "widget." + m_model.selectedWidget() : m_location.page;
    auto [it, fresh] = m_expandedGroups.try_emplace(key);
    auto& expanded = it->second;
    for (auto& group : groups) {
      const bool first = &group == &groups.front();
      if (!first) {
        stack->addChild(dividerLine(1));
      }
      auto section = std::make_unique<Collapsible>();
      // Group headers outrank row titles by size and spacing; rows use inset dividers, groups full-width ones.
      section->setHeaderPadding(6, 12);
      section->headerInput()->setTabFocusKey("section-" + group.id);
      auto heading = row(Style::spaceMd);
      heading->setMinHeight(48);
      auto title = text(group.title, Style::fontSizeTitle + 1, ColorRole::OnSurface, FontWeight::Bold, 0);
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
        if (open && rows->children().empty() && !fields.empty()) {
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
    if (std::ranges::contains(barSlots, std::string_view(fields.front()->id), &BarSlot::id)) {
      m_widgets.addWidgetSections(rows, m_contentWidth);
      return;
    }
    if (fields.size() == 2 && fields.front()->pairedWith == fields.back()->id) {
      rows.addChild(settingRow(*fields.front(), fields.back()));
      return;
    }
    for (const auto* field : fields) {
      if (field != fields.front()) {
        auto inset = column(0);
        inset->setPadding(0, Style::spaceMd);
        inset->addChild(dividerLine(1));
        rows.addChild(std::move(inset));
      }
      rows.addChild(settingRow(*field));
    }
  }

  std::unique_ptr<Node> SettingsWindow::settingRow(const Setting& s, const Setting* upper) {
    if (!m_model.supported(s) || (upper && !m_model.supported(*upper))) {
      auto line = row(Style::spaceSm);
      line->setPadding(Style::spaceMd);
      line->addChild(copyBlock(s.title(), i18n::tr("settings.controls.unsupported"), Style::fontSizeBody));
      return line;
    }
    if (s.control == Control::List || s.control == Control::ChordList || s.control == Control::MultiSelect) {
      auto block = column(Style::spaceSm);
      block->setPadding(Style::spaceMd);
      if (s.id != "theme.templates.builtin_ids") {
        block->addChild(copyBlock(s.title(), s.description(), Style::fontSizeBody));
      }
      if (!s.inheritsFrom.empty() && s.storage == Storage::Entry) {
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
          block->addChild(
              text(i18n::tr("settings.controls.inherited"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
          );
        }
      }
      if (!controlEnabled(s)) {
        block->addChild(
            text(i18n::tr("settings.controls.unused"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
        );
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
      } else if (s.control == Control::List || s.control == Control::ChordList) {
        m_widgets.addListEditor(*block, s);
      } else {
        block->addChild(control(s, nullptr));
      }
      if (m_highlight == s.id) {
        m_highlightNode = block.get();
      }
      return block;
    }
    const float rowWidth = s.storage == Storage::Widget && m_pickerResults ? m_pickerResults->width() : m_contentWidth;
    auto line = rowWidth < 650 ? column(Style::spaceSm) : row(Style::spaceLg);
    line->setPadding(Style::spaceMd, Style::spaceMd);
    line->setMinHeight(64);
    auto copy = upper ? copyBlock(
                            i18n::tr("settings.controls.thresholds"), i18n::tr("settings.controls.thresholds-hint"),
                            Style::fontSizeBody
                        )
                      : copyBlock(s.title(), s.description(), Style::fontSizeBody);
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
    if (m_highlight == s.id || (upper && m_highlight == upper->id)) {
      line->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
      line->setBorder(colorSpecFromRole(ColorRole::Primary), 1);
      line->setRadius(Style::radiusLg);
      m_highlightNode = line.get();
    }
    if (rowWidth < 650) {
      auto controls = row(Style::spaceSm);
      controls->setJustify(FlexJustify::End);
      controls->addChild(control(s, upper));
      line->addChild(std::move(controls));
    } else {
      line->addChild(control(s, upper));
    }
    return line;
  }

  bool SettingsWindow::controlEnabled(const Setting& s) const {
    if (!m_model.supported(s) || (s.usesDesktop() && !canEditDesktop()) || (s.usesUmbriel() && !m_umbriel.writable())) {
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

  std::unique_ptr<Node> SettingsWindow::control(const Setting& s, const Setting* upper) {
    const Value& value = m_model.get(s);
    const bool active = controlEnabled(s) && (!upper || controlEnabled(*upper));
    const float rowWidth = s.storage == Storage::Widget && m_pickerResults ? m_pickerResults->width() : m_contentWidth;
    const auto width = m_model.editingRule(s) ? 310.F : std::clamp(rowWidth * .43F, 232.F, 310.F);
    switch (s.control) {
    case Control::List:
    case Control::ChordList:
      return column(0);
    case Control::MultiSelect:
      return checkChoices(m_model, s, [this, &s](StringList next) { change(s, std::move(next)); });
    case Control::Toggle: {
      auto toggle = ui::toggle({
          .checkedImmediate = std::get<bool>(value),
          .enabled = active,
          .configure = [&s](Toggle& control) { control.setTabFocusKey(s.id); },
      });
      toggle->setOnChange([this, &s, ptr = toggle.get()](bool v) {
        if (!m_model.set(s, v)) {
          ptr->setCheckedImmediate(std::get<bool>(m_model.get(s)));
          feedback(i18n::tr("settings.displays.keep-one"), Notice::Warning);
          return;
        }
        commitSetting(s);
        feedback();
        m_previewDirty = true;
      });
      return toggle;
    }
    case Control::FontFamily:
    case Control::FontWeight:
      return fontControl(m_model, s, width, active, [this, &s](const Value& next) { change(s, next); });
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
      std::erase_if(choices, [&](const std::string& choice) { return !m_model.allowed(s, Value{choice}); });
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
      case ChoiceSource::FrameRates:
        for (const auto& fps : s.choices) {
          labels.push_back(i18n::tr("settings.schema.audio.spectrum-frame-rate.option", "fps", fps));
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
                .maxValue = s.maxFrom.empty() ? s.maximum : std::get<int>(m_model.get(s.maxFrom)),
                .step = 1,
                .value = *n,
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
      auto controls = column(Style::spaceSm);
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
      auto it = std::ranges::find(tokens, current);
      controls->addChild(
          ui::select({
              .options = std::move(labels),
              .selectedIndex = custom  ? tokens.size() - 1
                  : it == tokens.end() ? 0
                                       : static_cast<std::size_t>(std::distance(tokens.begin(), it)),
              .optionIndicators = std::move(indicators),
              .enabled = active,
              .width = width,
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
            .enabled = active,
            .width = width,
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
      b->addChild(button(
          i18n::tr("settings.controls.change"), "chevron-right", [this, &s] { beginAppPicker(s); },
          ButtonVariant::Outline, Style::controlHeight
      ));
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
