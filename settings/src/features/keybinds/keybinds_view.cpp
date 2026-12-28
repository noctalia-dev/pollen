#include "app/page_host.h"
#include "core/input/key_chord.h"
#include "features/keybinds/desktop_shortcuts.h"
#include "features/keybinds/keybinds_editor.h"
#include "features/keybinds/shortcut_groups.h"
#include "features/scratchpads/scratchpad_controls.h"
#include "i18n/i18n.h"
#include "ui/controls/input.h"
#include "ui/controls/keybind_recorder.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "ui/option_section.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <limits>

namespace pollen {
  using namespace parts;

  namespace {
    constexpr float kDialogWidth = 710;
    constexpr std::size_t kPreviewRows = 3;
  } // namespace

  KeybindsEditor::KeybindsEditor(KeybindsHost host) : m_host(std::move(host)) {}

  void KeybindsEditor::addList(Flex& content, const PageHost& page, SettingControls& controls) {
    if (!desktop && !actionsLoaded()) {
      content.addChild(infoBox(i18n::tr("settings.keybinds.actions-unavailable")));
    }
    auto& query = desktop ? m_desktopFilter : m_filter;
    auto filter = row(Style::spaceSm);
    filter->addChild(
        ui::input({
            .value = query,
            .placeholder = i18n::tr(desktop ? "settings.keybinds.desktop-filter" : "settings.keybinds.filter"),
            .controlHeight = Style::controlHeight,
            .clearButtonEnabled = true,
            .flexGrow = 1,
            .onChange =
                [this, &query](const std::string& value) {
                  query = value;
                  m_host.requestBody();
                },
            .configure = [](Input& field) { field.inputArea()->setTabFocusKey("keybind-filter"); },
        })
    );
    if (!desktop) {
      auto add = addButton(i18n::tr("settings.keybinds.add"), [this] { edit(std::nullopt); });
      add->inputArea()->setTabFocusKey("add-keybind");
      filter->addChild(std::move(add));
    }
    content.addChild(std::move(filter));

    const auto search = StringUtils::trimView(query);
    if (desktop) {
      const auto fields = desktopShortcuts(m_host.model, search);
      if (fields.empty()) {
        content.addChild(infoBox(i18n::tr("settings.keybinds.empty")));
      } else {
        addDesktopShortcuts(content, page, controls, fields);
      }
      return;
    }

    auto groups = shortcutGroups(m_host.model, search);
    for (auto& group : groups) {
      auto heading = row(Style::spaceSm);
      heading->addChild(sectionTitle(group.title));
      if (!group.overlaps.empty()) {
        heading->addChild(icon("alert-circle", Style::fontSizeTitle, ColorRole::Error));
        heading->addChild(text(
            i18n::trp("settings.keybinds.overlap-option", static_cast<long>(group.overlaps.size())),
            Style::fontSizeCaption, ColorRole::Error
        ));
      }
      heading->addChild(ui::spacer());
      heading->addChild(text(
          i18n::trp("settings.keybinds.count", static_cast<long>(group.indices.size())), Style::fontSizeCaption,
          ColorRole::OnSurfaceVariant
      ));
      auto summary = column(0);
      const auto count = search.empty() ? std::min(kPreviewRows, group.indices.size()) : group.indices.size();
      addGlobalShortcuts(*summary, page.layout.width, group, std::span(group.indices).first(count));
      const auto id = group.id;
      std::function<void(Flex&)> more;
      if (count < group.indices.size()) {
        more = [this, width = page.layout.width, group = std::move(group), count](Flex& rows) {
          addGlobalShortcuts(rows, width, group, std::span(group.indices).subspan(count));
        };
      }
      addOptionCard(
          content, std::move(heading), std::move(summary), std::move(more),
          {.id = "shortcut-group-" + id,
           .always = alwaysExpanded(m_host.model),
           .expanded = m_expanded.contains(id),
           .onToggle = [this, id](bool open) {
             if (open) {
               m_expanded.insert(id);
             } else {
               m_expanded.erase(id);
             }
           }}
      );
    }
    if (groups.empty()) {
      const bool empty = m_host.model.keybinds.items().empty();
      auto list = card();
      list->addChild(text(
          i18n::tr(empty ? "settings.keybinds.empty-saved" : "settings.keybinds.empty"), Style::fontSizeTitle,
          ColorRole::OnSurface, FontWeight::SemiBold
      ));
      list->addChild(text(
          i18n::tr(empty ? "settings.keybinds.scope" : "settings.keybinds.empty-hint"), Style::fontSizeCaption,
          ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
      ));
      content.addChild(std::move(list));
    }
    content.addChild(infoBox(i18n::tr("settings.keybinds.app-hint")));
  }

  void KeybindsEditor::addGlobalShortcuts(
      Flex& content, float contentWidth, const ShortcutGroup& group, std::span<const std::size_t> indices
  ) {
    for (const auto i : indices) {
      const auto& keybind = m_host.model.keybinds.items()[i];
      auto line = row(Style::spaceSm);
      line->setPadding(Style::spaceXs, Style::spaceMd);
      line->addChild(icon(
          keybind.trigger.contains("Wheel") || keybind.trigger.contains("Mouse") ? "mouse" : "keyboard",
          Style::fontSizeTitle * 1.125F, ColorRole::OnSurfaceVariant
      ));
      const bool isDefault = m_host.model.keybinds.isDefault(i);
      std::vector<std::string> details;
      if (isDefault) {
        details.push_back(i18n::tr("settings.controls.inherited"));
      }
      if (!keybind.context.empty()) {
        details.push_back(i18n::tr("settings.keybinds.submap", "context", keybind.context));
      }
      if (!keybind.nextSubmap.empty()) {
        details.push_back(actionLabel("submap " + keybind.nextSubmap));
      }
      if (!keybind.release.empty()) {
        details.push_back(i18n::tr("settings.keybinds.release"));
        if (!keybind.action.empty()) {
          details.push_back(actionLabel(keybind.release));
        }
      }
      auto copy = copyBlock(keybindActionLabel(keybind), StringUtils::join(details, " · "), Style::fontSizeBody);
      if (group.overlaps.contains(i)) {
        copy->addChild(text(
            i18n::tr(
                "settings.keybinds.overlap", "keys",
                keybindLabel(m_host.model.keybinds.items().at(group.overlaps.at(i)).trigger)
            ),
            Style::fontSizeCaption, ColorRole::Primary, FontWeight::Medium, 0
        ));
      }
      line->addChild(std::move(copy));
      auto key = column(3);
      key->setStyleRadius(Style::radiusMd);
      key->setPadding(Style::spaceXs, Style::spaceSm);
      key->setFill(colorSpecFromRole(ColorRole::SurfaceContainer));
      key->setSize(std::min(228.F, contentWidth * .36F), 0);
      key->addChild(
          text(keybindLabel(keybind.trigger), Style::fontSizeCaption, ColorRole::OnSurface, FontWeight::Medium, 0)
      );
      line->addChild(std::move(key));
      auto editButton = button("", "edit", [this, i] { edit(i); }, ButtonVariant::Ghost, Style::controlHeightSm);
      editButton->inputArea()->setTabFocusKey(std::format("edit-keybind-{}", i));
      editButton->setTooltip(i18n::tr("settings.keybinds.edit"));
      line->addChild(std::move(editButton));
      if (!isDefault && m_host.model.keybinds.hasDefault(i)) {
        line->addChild(resetButton(keybindActionLabel(keybind), std::format("reset-keybind-{}", i), [this, i] {
          remove(i);
        }));
      } else {
        auto trash = button("", "trash", [this, i] { remove(i); }, ButtonVariant::Ghost, Style::controlHeightSm);
        trash->setTooltip(i18n::tr("settings.keybinds.remove"));
        line->addChild(std::move(trash));
      }
      content.addChild(std::move(line));
    }
  }

  void KeybindsEditor::remove(std::size_t index, std::string_view target) {
    const bool reset = !m_host.model.keybinds.isDefault(index) && m_host.model.keybinds.hasDefault(index);
    const auto name = keybindActionLabel(m_host.model.keybinds.items().at(index));
    if (!m_host.model.restoreKeybind(index, target)) {
      openScratchpadPrompt(
          m_host.dialogs,
          {i18n::tr("settings.scratchpads.reset"), i18n::tr("settings.window.reset", "name", name),
           m_host.model.scratchpadTargets(), [this, index](std::string_view next) { remove(index, next); }}
      );
      return;
    }
    m_host.requestBody();
    if (m_host.saveUmbriel()) {
      m_host.feedback(
          reset ? i18n::tr("settings.window.reset-done", "name", name) : i18n::tr("settings.keybinds.removed"),
          Notice::Success
      );
    }
  }

  void KeybindsEditor::edit(std::optional<std::size_t> index) {
    m_index = index;
    m_draft = index ? m_host.model.keybinds.items().at(*index) : Keybind{};
    m_showAdvanced = m_draft.usesAdvancedOptions();
    m_view = View::Editor;
    m_typeTrigger = false;
    m_typeCommands = false;
    m_host.clearFeedback();
    m_host.dialogs.open([this] { return dialog(); }, "keybind-trigger");
  }

  Dialog KeybindsEditor::dialog() {
    if (m_view == View::PressActions || m_view == View::ReleaseActions) {
      return actionDialog();
    }
    return {
        .glyph = "keyboard",
        .title = i18n::tr(m_index ? "settings.keybinds.edit" : "settings.keybinds.add"),
        .width = kDialogWidth,
        .height = std::numeric_limits<float>::infinity(),
        .content =
            DraftContent{
                .fill =
                    [this](ScrollView& body, Flex& footer) {
                      body.content()->setPadding(Style::spaceSm, 0);
                      addEditor(body, 310);
                      addSaveActions(
                          footer, i18n::tr("settings.keybinds.save"), i18n::tr("settings.keybinds.save-hint"),
                          [this] { save(); }, [this] { m_host.dialogs.close(); }
                      );
                    },
            },
        .submit = [this] { save(); },
    };
  }

  Dialog KeybindsEditor::actionDialog() {
    return {
        .title = i18n::tr("settings.keybinds.choose"),
        .width = kDialogWidth,
        .height = 850,
        .content = OptionContent{
            .placeholder = i18n::tr("settings.keybinds.search-actions"),
            .empty = i18n::tr("settings.keybinds.no-actions"),
            .fill =
                [this](Flex& list, std::string_view query, std::size_t /*limit*/) {
                  const auto matches = matchingActions(query, m_actionCategory);
                  Flex* group = nullptr;
                  std::string_view category;
                  for (const auto* action : matches) {
                    if (!group || category != action->group) {
                      category = action->group;
                      group = &optionGroup(list, m_actionCategory == "All" ? optionLabel(category) : "");
                    }
                    group->addChild(
                        optionItem(action->title(), {}, [this, action] { returnFromPicker(action); }, action->name)
                    );
                  }
                  return matches.size();
                },
            .submit =
                [this](std::string_view query) {
                  if (const auto matches = matchingActions(query, m_actionCategory); !matches.empty()) {
                    returnFromPicker(matches.front());
                  }
                },
            .addFilter =
                [this](Flex& line) {
                  const auto groups = actionGroups();
                  line.addChild(
                      ui::select({
                          .options = optionLabels(groups),
                          .selectedIndex =
                              static_cast<std::size_t>(std::ranges::find(groups, m_actionCategory) - groups.begin()),
                          .controlHeight = Style::controlHeight,
                          .width = 180,
                          .height = Style::controlHeight,
                          .onSelectionChanged = [this, groups](std::size_t i, std::string_view) {
                            m_actionCategory = groups.at(i);
                            m_host.dialogs.refreshOptions();
                          },
                      })
                  );
                },
            .gap = 16,
        },
        .back = [this] { returnFromPicker(); },
    };
  }

  void KeybindsEditor::save() {
    if (const auto error = m_host.model.keybinds.validate(m_draft, m_index)) {
      m_host.feedback(*error, Notice::Warning);
      return;
    }
    if (auto error = m_host.model.scratchpadKeybindError(m_draft)) {
      m_host.feedback(*error, Notice::Warning);
      return;
    }
    if (!m_host.model.keybinds.save(m_draft, m_index)) {
      m_host.feedback(i18n::tr("settings.window.save-failed"), Notice::Error);
      return;
    }
    if (StringUtils::trimView(m_filter).empty()) {
      m_expanded.insert(keybindGroup(m_draft));
    }
    m_host.dialogs.close();
    m_host.requestBody();
    if (m_host.saveUmbriel()) {
      m_host.feedback(i18n::tr("settings.keybinds.saved"), Notice::Success);
    }
  }

  namespace {
    auto optionRow(Flex& group, std::string_view title, std::string_view detail = {}) {
      auto line = row(Style::spaceMd);
      line->setPadding(Style::spaceSm, Style::spaceMd);
      line->addChild(copyBlock(title, detail, Style::fontSizeBody));
      auto* result = line.get();
      group.addChild(std::move(line));
      return result;
    }

    void keybindFlag(Flex& group, std::string_view title, bool& value, std::string_view hint = {}) {
      auto flag = ui::toggle({.checkedImmediate = value, .onChange = [&value](bool next) { value = next; }});
      optionRow(group, title, hint)->addChild(std::move(flag));
    }

    void
    addActionArguments(Flex& group, const ActionInfo& action, std::string& command, float width, std::string_view key) {
      const auto args = StringUtils::trimView(std::string_view(command).substr(action.name.size()));
      // Only a plain workspace index fits a stepper. Keep names and extra flags intact.
      if (action.arguments.contains(kWorkspaceIndexArg) && args.starts_with("--index ")) {
        int index = 0;
        const auto value = args.substr(8);
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), index);
        if (error == std::errc{} && end == value.data() + value.size() && index >= 1 && index <= 64) {
          optionRow(group, i18n::tr("settings.keybinds.workspace-number"))
              ->addChild(
                  ui::stepper({
                      .minValue = 1,
                      .maxValue = 64,
                      .value = index,
                      .onValueChanged = [&command, &action](int n) {
                        command = action.name + " --index " + std::to_string(n);
                      },
                  })
              );
          return;
        }
      }
      const auto spec = std::string_view(action.arguments);
      if (spec.ends_with('>') && spec.contains('|') && !spec.contains(' ')) {
        StringList values, labels;
        for (const auto part : StringUtils::split(spec.substr(1, spec.size() - 2), '|')) {
          values.emplace_back(part);
          labels.push_back(optionLabel(StringUtils::replaceAll(part, "_", " ")));
        }
        auto select = ui::select(
            {.options = std::move(labels),
             .placeholder = i18n::tr("settings.keybinds.choose-value"),
             .width = width,
             .height = Style::controlHeight,
             .onSelectionChanged = [&command, &action, values](std::size_t i, std::string_view) {
               command = action.name + " " + values.at(i);
             }}
        );
        if (const auto it = std::ranges::find(values, args); it != values.end()) {
          select->setSelectedIndexSilently(static_cast<std::size_t>(std::distance(values.begin(), it)));
        } else {
          select->clearSelection();
        }
        optionRow(group, i18n::tr("settings.keybinds.value"))->addChild(std::move(select));
        return;
      }
      const bool app = spec == "<cmd...>";
      auto input = ui::input({
          .value = std::string(args),
          .placeholder = app ? i18n::tr("settings.keybinds.command-hint") : action.arguments,
          .controlHeight = Style::controlHeight,
          .width = width,
          .height = Style::controlHeight,
          .onChange = [&command, &action](const std::string& value) {
            command = value.empty() ? action.name : action.name + " " + value;
          },
      });
      input->inputArea()->setTabFocusKey(std::string(key) + "-args");
      optionRow(group, i18n::tr(app ? "settings.keybinds.command" : "settings.keybinds.arguments"))
          ->addChild(std::move(input));
    }

    void advancedBehavior(Flex& group, Keybind& draft) {
      optionRow(group, i18n::tr("settings.keybinds.cooldown"), i18n::tr("settings.keybinds.cooldown-hint"))
          ->addChild(
              ui::stepper({
                  .minValue = 0,
                  .maxValue = 3600000,
                  .step = 50,
                  .value = draft.cooldownMs,
                  .valueSuffix = " ms",
                  .onValueChanged = [&draft](int n) { draft.cooldownMs = n; },
              })
          );
      keybindFlag(group, i18n::tr("settings.keybinds.locked"), draft.allowLocked);
      keybindFlag(
          group, i18n::tr("settings.keybinds.inhibited"), draft.allowInhibited,
          i18n::tr("settings.keybinds.inhibited-hint")
      );
    }
  } // namespace

  void KeybindsEditor::addSubmapChoice(Flex& line, SubmapField field, std::string& value, float width) {
    // The submap action stores the whole command. The other fields store only a name.
    const auto encode = [field](const std::string& name) {
      if (field == SubmapField::Action) {
        return name.empty() ? std::string("submap") : "submap " + name;
      }
      return name;
    };
    auto names = m_host.model.keybinds.submaps(m_draft);
    if (field != SubmapField::Active) {
      names.insert(names.begin(), "reset");
    }
    names.insert(names.begin(), "");
    StringList labels = names;
    if (field == SubmapField::Active) {
      labels.front() = i18n::tr("settings.keybinds.default");
    } else {
      labels.front() =
          i18n::tr(field == SubmapField::After ? "settings.keybinds.keep-submap" : "settings.keybinds.choose-submap");
      labels[1] = i18n::tr("settings.keybinds.previous-submap");
    }
    labels.push_back(i18n::tr("settings.keybinds.new-submap"));
    auto select = ui::select(
        {.options = std::move(labels),
         .controlHeight = Style::controlHeight,
         .width = width,
         .height = Style::controlHeight}
    );
    auto current = std::string_view(value);
    if (field == SubmapField::Action) {
      current = StringUtils::trimView(current.substr(std::string_view("submap").size()));
    }
    const auto initial = std::ranges::find(names, current);
    select->setSelectedIndexSilently(static_cast<std::size_t>(std::distance(names.begin(), initial)));
    const bool editingName = initial == names.end();
    auto name = ui::input(
        {.value = editingName ? std::string(current) : "",
         .placeholder = i18n::tr("settings.keybinds.submap-name"),
         .controlHeight = Style::controlHeight,
         .height = Style::controlHeight,
         .flexGrow = 1,
         .onChange = [&value, encode](const auto& text) { value = encode(StringUtils::trim(text)); }}
    );
    auto* input = name.get();
    auto* picker = select.get();
    auto clear = button(
        "", "x",
        [picker, input] {
          input->setValue("");
          picker->setSelectedIndex(0);
        },
        ButtonVariant::Ghost, Style::controlHeight
    );
    clear->setTooltip(i18n::tr("common.cancel"));
    auto editRow = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm, .width = width});
    editRow->addChild(std::move(name));
    editRow->addChild(std::move(clear));
    editRow->setVisible(editingName);
    select->setVisible(!editingName);
    select->setOnSelectionChanged([this, &value, names, picker, input, encode,
                                   editRow = editRow.get()](std::size_t i, std::string_view) {
      const bool custom = i == names.size();
      picker->setVisible(!custom);
      editRow->setVisible(custom);
      value = encode(custom ? "" : names.at(i));
      if (custom) {
        m_host.setFocus(input->inputArea());
      }
      m_host.requestLayout();
    });
    line.addChild(std::move(select));
    line.addChild(std::move(editRow));
  }

  void KeybindsEditor::addEditor(ScrollView& body, float width) {
    auto& content = *body.content();
    addFields(body, width);
    auto& behavior = optionGroup(content, i18n::tr("settings.keybinds.behavior"));
    keybindFlag(behavior, i18n::tr("settings.keybinds.repeat"), m_draft.repeat);

    auto section = column(Style::spaceXs);
    auto expand = button(
        i18n::tr("settings.keybinds.advanced"), m_showAdvanced ? "chevron-up" : "chevron-down",
        [this] {
          m_showAdvanced = !m_showAdvanced;
          m_host.dialogs.rebuild("keybind-advanced");
        },
        ButtonVariant::Ghost, Style::controlHeight
    );
    expand->inputArea()->setTabFocusKey("keybind-advanced");
    expand->setContentAlign(ButtonContentAlign::Start);
    expand->setPadding(Style::spaceXs, 0);
    expand->setFont({.size = Style::fontSizeBody, .weight = FontWeight::SemiBold});
    section->addChild(std::move(expand));
    if (m_host.dialogs.focus() == "keybind-advanced") {
      body.requestScrollIntoView(section.get());
    }
    if (m_showAdvanced) {
      auto fields = card(3, 0);
      optionRow(*fields, i18n::tr("settings.keybinds.type-commands"), i18n::tr("settings.keybinds.type-commands-hint"))
          ->addChild(
              ui::toggle({
                  .checkedImmediate = m_typeCommands,
                  .onChange = [this](bool typed) {
                    m_typeCommands = typed;
                    m_host.dialogs.rebuild("keybind-press");
                  },
              })
          );
      advancedBehavior(*fields, m_draft);
      section->addChild(std::move(fields));
    }
    content.addChild(std::move(section));
    if (m_showAdvanced) {
      auto& submaps =
          optionGroup(content, i18n::tr("settings.keybinds.submaps"), i18n::tr("settings.keybinds.submaps-hint"));
      auto* active =
          optionRow(submaps, i18n::tr("settings.keybinds.context"), i18n::tr("settings.keybinds.context-hint"));
      addSubmapChoice(*active, SubmapField::Active, m_draft.context, width);
      auto* after = optionRow(submaps, i18n::tr("settings.keybinds.switch"), i18n::tr("settings.keybinds.switch-hint"));
      addSubmapChoice(*after, SubmapField::After, m_draft.nextSubmap, width);
    }
  }

  void KeybindsEditor::addFields(ScrollView& body, float width) {
    auto& group = optionGroup(*body.content(), i18n::tr("settings.keybinds.shortcut"));
    auto* trigger = optionRow(
        group, i18n::tr("settings.keybinds.trigger"), m_typeTrigger ? i18n::tr("settings.keybinds.trigger-hint") : ""
    );
    const float triggerWidth = width - Style::controlHeight - trigger->gap();
    if (m_typeTrigger) {
      addTriggerInput(*trigger, triggerWidth);
    } else {
      addTriggerRecorder(*trigger, triggerWidth);
    }
    auto mode = button(
        "", m_typeTrigger ? "keyboard" : "pencil",
        [this] {
          m_typeTrigger = !m_typeTrigger;
          m_host.dialogs.rebuild("keybind-trigger");
        },
        ButtonVariant::Ghost, Style::controlHeight
    );
    mode->setTooltip(i18n::tr(m_typeTrigger ? "settings.keybinds.record" : "settings.keybinds.type-shortcut"));
    trigger->addChild(std::move(mode));
    addActionField(body, group, false, width);
    addActionField(body, group, true, width);
  }

  void KeybindsEditor::addTriggerInput(Flex& line, float width) {
    auto input = ui::input(
        {.value = m_draft.trigger,
         .placeholder = "Mod+Return",
         .controlHeight = Style::controlHeight,
         .clearButtonEnabled = true,
         .width = width,
         .height = Style::controlHeight}
    );
    input->setOnChange([this, triggerInput = input.get()](const std::string& next) {
      m_draft.trigger = next;
      auto conflict = m_host.model.keybinds.conflict(next, m_draft.context, m_index);
      triggerInput->setInvalid(conflict.has_value());
      m_host.clearFeedback();
      m_host.feedback(conflict.value_or(""), Notice::Warning);
    });
    input->inputArea()->setTabFocusKey("keybind-trigger");
    line.addChild(std::move(input));
  }

  void KeybindsEditor::addTriggerRecorder(Flex& line, float width) {
    auto record = std::make_unique<KeybindRecorder>();
    record->setAllowSuper(true);
    record->setModifierPolicy(ModifierPolicy::Optional);
    record->setTabFocusKey("keybind-trigger");
    record->setUnsetPlaceholder(
        m_draft.trigger.empty() ? i18n::tr("settings.keybinds.record") : keybindLabel(m_draft.trigger)
    );
    record->setRecordingPlaceholder(i18n::tr("settings.controls.press"));
    record->setSize(width, Style::controlHeightLg);
    record->setOnCommit([this, recorder = record.get()](KeyChord chord) {
      auto spec = keyChordToString(chord);
      // The toolkit records the candidate before this callback. Keep our last accepted placeholder on a conflict.
      recorder->setChord(std::nullopt);
      if (auto conflict = m_host.model.keybinds.conflict(spec, m_draft.context, m_index)) {
        m_host.feedback(*conflict, Notice::Warning);
        return;
      }
      m_host.clearFeedback();
      m_host.feedback("", Notice::Info);
      const auto& modKey = std::get<std::string>(m_host.model.get("general.mod_key"));
      const std::string modifier = modKey == "Automatic" ? "Super" : modKey;
      if (auto p = spec.find(modifier + "+"); p != std::string::npos) {
        spec.replace(p, modifier.size(), "Mod");
      }
      m_draft.trigger = spec;
      recorder->setUnsetPlaceholder(keybindLabel(spec));
    });
    line.addChild(std::move(record));
  }

  void KeybindsEditor::addActionField(ScrollView& body, Flex& group, bool release, float width) {
    auto& command = release ? m_draft.release : m_draft.action;
    const auto* key = release ? "keybind-release" : "keybind-press";
    auto* line = optionRow(group, i18n::tr(release ? "settings.keybinds.release" : "settings.keybinds.press"));
    if (m_typeCommands) {
      auto input = ui::input(
          {.value = command,
           .placeholder = release ? i18n::tr("settings.keybinds.none") : "window-close",
           .controlHeight = Style::controlHeight,
           .clearButtonEnabled = true,
           .width = width,
           .height = Style::controlHeight,
           .onChange = [&command](const auto& next) { command = next; }}
      );
      input->inputArea()->setTabFocusKey(key);
      line->addChild(std::move(input));
      return;
    }
    const auto* action = findAction(actionName(command));
    const bool arguments = action && action->arguments.starts_with('<') && !command.starts_with(kDesktopCommand);
    const auto target = scratchpadTarget(command);
    const auto option = action ? action->toggle() : std::nullopt;
    const auto title = command.empty()  ? i18n::tr(release ? "settings.keybinds.none" : "settings.keybinds.choose")
        : arguments || target || option ? action->title()
                                        : actionLabel(command);
    auto choose = button(
        title, "list-details",
        [this, release] {
          m_actionCategory = "All";
          m_view = release ? View::ReleaseActions : View::PressActions;
          m_host.dialogs.rebuild();
        },
        ButtonVariant::Outline, Style::controlHeight
    );
    choose->setContentAlign(ButtonContentAlign::Start);
    const auto* base = m_index ? m_host.model.keybinds.defaultFor(*m_index) : nullptr;
    const bool canClear = !command.empty() && (release || !base || !base->requiresPress);
    choose->setSize(canClear ? width - Style::controlHeightSm - line->gap() : width, Style::controlHeight);
    choose->inputArea()->setTabFocusKey(key);
    if (!command.empty()) {
      choose->setTooltip(command);
    }
    auto* actionButton = choose.get();
    line->addChild(std::move(choose));
    if (canClear) {
      auto clear = button(
          "", "x",
          [this, &command, key] {
            command.clear();
            m_host.dialogs.rebuild(key);
          },
          ButtonVariant::Ghost, Style::controlHeightSm
      );
      clear->setTooltip(i18n::tr("settings.keybinds.clear-action"));
      line->addChild(std::move(clear));
    }
    if (option) {
      optionRow(group, i18n::tr(option->labelKey), i18n::tr(option->hintKey))
          ->addChild(
              ui::toggle({
                  .checkedImmediate = option->checked(command).value_or(option->defaultChecked),
                  .onChange = [&command, actionButton, toggle = *option](bool enabled) {
                    command = toggle.command(enabled, command);
                    actionButton->setTooltip(command);
                  },
              })
          );
    } else if (target) {
      optionRow(group, i18n::tr("settings.collections.scratchpad"))
          ->addChild(scratchpadSelect(m_host.model, *target, width, false, [&command](const auto& name) {
            command = scratchpadCommand(command, name);
          }));
    } else if (arguments && action->name == "submap") {
      addSubmapChoice(
          *optionRow(group, i18n::tr("settings.keybinds.target-submap")), SubmapField::Action, command, width
      );
    } else if (arguments) {
      addActionArguments(group, *action, command, width, key);
    }
    if (m_host.dialogs.focus() == key) {
      body.requestScrollIntoView(group.children().back().get());
    }
  }

  void KeybindsEditor::returnFromPicker(const ActionInfo* action) {
    const bool release = m_view == View::ReleaseActions;
    auto& command = release ? m_draft.release : m_draft.action;
    if (action && actionName(command) != action->name) {
      command = action->name;
      if (!release && !m_index && command.starts_with(kDesktopCommand)) {
        m_draft.repeat = action->repeats;
      }
      if (scratchpadTarget(command)) {
        const auto targets = m_host.model.scratchpadTargets();
        if (targets.size() == 1) {
          command = scratchpadCommand(command, targets.front());
        }
      } else if (action->arguments.starts_with("<name>") && action->arguments.contains(kWorkspaceIndexArg)) {
        command += " --index 1";
      }
    }
    m_view = View::Editor;
    m_host.dialogs.rebuild(release ? "keybind-release" : "keybind-press");
  }

} // namespace pollen
