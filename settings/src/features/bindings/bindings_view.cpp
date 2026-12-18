#include "app/settings_window.h"
#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "ui/controls/input.h"
#include "ui/controls/keybind_recorder.h"
#include "ui/controls/select.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <charconv>
#include <format>
#include <ranges>

namespace pollen {
  using namespace parts;

  void SettingsWindow::addBindings(Flex& content) {
    auto introduction = card(13, 9);
    auto heading = row(10);
    heading->addChild(copyBlock(
        i18n::tr("settings.bindings.title"),
        i18n::trp("settings.bindings.count", static_cast<long>(m_model.bindings.items().size())), 16
    ));
    auto add = button(
        i18n::tr("settings.bindings.add"), "plus", [this] { editBinding(std::nullopt); }, ButtonVariant::Primary, 42
    );
    add->inputArea()->setTabFocusKey("add-binding");
    heading->addChild(std::move(add));
    introduction->addChild(std::move(heading));
    auto filter = row(9);
    filter->addChild(
        ui::input({
            .value = m_bindings.filter,
            .placeholder = i18n::tr("settings.bindings.filter"),
            .controlHeight = 38,
            .flexGrow = 1,
            .onChange =
                [this](const std::string& v) {
                  m_bindings.filter = v;
                  requestBody(true);
                },
            .configure = [](Input& field) { field.inputArea()->setTabFocusKey("binding-filter"); },
        })
    );
    std::vector<std::string> groups{"All",     "Apps",       "Media & brightness", "Focus",      "Move & size",
                                    "Windows", "Workspaces", "Overview",           "Scratchpad", "Screencasting",
                                    "System"};
    filter->addChild(
        ui::select({
            .options = optionLabels(groups),
            .selectedIndex =
                static_cast<std::size_t>(std::distance(groups.begin(), std::ranges::find(groups, m_bindings.group))),
            .width = 200,
            .height = 38,
            .onSelectionChanged = [this, groups](std::size_t i, std::string_view) {
              m_bindings.group = groups.at(i);
              requestBody(true);
            },
        })
    );
    introduction->addChild(std::move(filter));
    content.addChild(std::move(introduction));

    const auto overlaps = m_model.bindings.overlaps(std::get<std::string>(m_model.get("general.mod_key")));
    auto list = card(5, 0);
    std::size_t matches = 0;
    for (std::size_t i = 0; i < m_model.bindings.items().size(); ++i) {
      const auto& binding = m_model.bindings.items()[i];
      if (m_bindings.group != "All" && bindingGroup(binding) != m_bindings.group) {
        continue;
      }
      if (!bindingMatches(binding, m_bindings.filter)) {
        continue;
      }
      if (matches++) {
        list->addChild(dividerLine(1));
      }
      auto line = row(10);
      line->setPadding(10, 11);
      line->addChild(icon(
          binding.trigger.contains("Wheel") || binding.trigger.contains("Mouse") ? "mouse" : "keyboard", 18,
          ColorRole::OnSurfaceVariant
      ));
      const bool isDefault = m_model.bindings.isDefault(i);
      auto details = optionLabel(bindingGroup(binding));
      if (isDefault) {
        details += " · " + i18n::tr("settings.controls.inherited");
      }
      if (!binding.context.empty()) {
        details += " · " + i18n::tr("settings.bindings.submap", "context", binding.context);
      }
      if (!binding.nextSubmap.empty()) {
        details += " · " + actionLabel("submap " + binding.nextSubmap);
      }
      if (!binding.release.empty()) {
        details += " · " + i18n::tr("settings.bindings.release");
        if (!binding.action.empty()) {
          details += " · " + actionLabel(binding.release);
        }
      }
      auto copy = copyBlock(bindingLabel(binding), details, 14);
      if (overlaps.contains(i)) {
        copy->addChild(text(
            i18n::tr(
                "settings.bindings.overlap", "keys", shortcutLabel(m_model.bindings.items().at(overlaps.at(i)).trigger)
            ),
            13, ColorRole::Primary, FontWeight::Medium, 0
        ));
      }
      line->addChild(std::move(copy));
      auto key = column(3);
      key->setRadius(7);
      key->setPadding(8, 10);
      key->setFill(colorSpecFromRole(ColorRole::SurfaceContainer));
      key->setSize(std::min(228.F, m_contentWidth * .36F), 0);
      key->addChild(text(shortcutLabel(binding.trigger), 13, ColorRole::OnSurface, FontWeight::Medium, 0));
      line->addChild(std::move(key));
      auto edit = button("", "edit", [this, i] { editBinding(i); }, ButtonVariant::Ghost, 34);
      edit->inputArea()->setTabFocusKey(std::format("edit-binding-{}", i));
      edit->setTooltip(i18n::tr("settings.bindings.edit"));
      line->addChild(std::move(edit));
      const bool reset = !isDefault && m_model.bindings.hasDefault(i);
      auto remove =
          button("", reset ? "arrow-back-up" : "trash", [this, i] { removeShortcut(i); }, ButtonVariant::Ghost, 34);
      remove->setTooltip(i18n::tr(reset ? "settings.window.restore-default" : "settings.bindings.remove"));
      line->addChild(std::move(remove));
      list->addChild(std::move(line));
    }
    if (matches == 0) {
      const bool empty = m_model.bindings.items().empty();
      list->setPadding(18);
      list->addChild(text(
          i18n::tr(empty ? "settings.bindings.empty-saved" : "settings.bindings.empty"), 15, ColorRole::OnSurface,
          FontWeight::SemiBold
      ));
      list->addChild(text(
          i18n::tr(empty ? "settings.bindings.scope" : "settings.bindings.empty-hint"), 13, ColorRole::OnSurfaceVariant,
          FontWeight::Normal, 0
      ));
    }
    content.addChild(std::move(list));
    auto note = card(12, 6);
    note->addChild(text(i18n::tr("settings.bindings.app-shortcuts"), 15, ColorRole::OnSurface, FontWeight::SemiBold));
    note->addChild(
        text(i18n::tr("settings.bindings.app-hint"), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0)
    );
    note->addChild(button(
        i18n::tr("settings.bindings.navigation"), "keyboard", [this] { navigate({"input", "navigation-keys"}); },
        ButtonVariant::Outline, 36
    ));
    content.addChild(std::move(note));
  }

  void SettingsWindow::editBinding(std::optional<std::size_t> index) {
    m_bindings.index = index;
    m_bindings.draft = index ? m_model.bindings.items().at(*index) : Binding{};
    m_bindings.showAdvanced = m_bindings.draft.usesAdvancedOptions();
    m_modal = BindingModal{BindingModal::View::Shortcut};
    m_pickerFocus = "binding-trigger";
    m_dispatcher.stashTabFocus();
    m_dispatcher.setFocus(nullptr);
    clearFeedback();
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::saveBinding() {
    if (const auto error = m_model.bindings.validate(m_bindings.draft, m_bindings.index)) {
      feedback(*error, Notice::Warning);
      return;
    }
    if (auto error = m_model.scratchpadBindingError(m_bindings.draft)) {
      feedback(*error, Notice::Warning);
      return;
    }
    if (!m_model.bindings.save(m_bindings.draft, m_bindings.index)) {
      feedback(i18n::tr("settings.window.save-failed"), Notice::Error);
      return;
    }
    closePicker();
    requestBody(true);
    if (syncUmbriel(UmbrielOperation::Save)) {
      feedback(i18n::tr("settings.bindings.saved"), Notice::Success);
    }
  }

  namespace {
    auto optionRow(Flex& group, std::string_view title, std::string_view detail = {}) {
      if (group.children().size() > 1) {
        group.addChild(dividerLine(1));
      }
      auto line = row(14);
      line->setPadding(8, 14);
      line->addChild(copyBlock(title, detail, 14));
      auto* result = line.get();
      group.addChild(std::move(line));
      return result;
    }

    void bindingFlag(Flex& group, std::string_view title, bool& value, std::string_view hint = {}) {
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
          optionRow(group, i18n::tr("settings.bindings.workspace-number"))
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
             .placeholder = i18n::tr("settings.bindings.choose-value"),
             .width = width,
             .height = 38,
             .onSelectionChanged = [&command, &action, values](std::size_t i, std::string_view) {
               command = action.name + " " + values.at(i);
             }}
        );
        if (const auto it = std::ranges::find(values, args); it != values.end()) {
          select->setSelectedIndexSilently(static_cast<std::size_t>(std::distance(values.begin(), it)));
        } else {
          select->clearSelection();
        }
        optionRow(group, i18n::tr("settings.bindings.value"))->addChild(std::move(select));
        return;
      }
      const bool app = spec == "<cmd...>";
      auto input = ui::input({
          .value = std::string(args),
          .placeholder = app ? i18n::tr("settings.bindings.command-hint") : action.arguments,
          .controlHeight = 38,
          .width = width,
          .height = 38,
          .onChange = [&command, &action](const std::string& value) {
            command = value.empty() ? action.name : action.name + " " + value;
          },
      });
      input->inputArea()->setTabFocusKey(std::string(key) + "-args");
      optionRow(group, i18n::tr(app ? "settings.bindings.command" : "settings.bindings.arguments"))
          ->addChild(std::move(input));
    }

    void advancedBehavior(Flex& group, Binding& draft) {
      optionRow(group, i18n::tr("settings.bindings.cooldown"), i18n::tr("settings.bindings.cooldown-hint"))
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
      bindingFlag(group, i18n::tr("settings.bindings.locked"), draft.allowLocked);
      bindingFlag(
          group, i18n::tr("settings.bindings.inhibited"), draft.allowInhibited,
          i18n::tr("settings.bindings.inhibited-hint")
      );
    }
  } // namespace

  void SettingsWindow::addSubmapChoice(Flex& line, SubmapField field, std::string& value) {
    // The submap action stores the whole command. The other fields store only a name.
    const auto encode = [field](const std::string& name) {
      if (field == SubmapField::Action) {
        return name.empty() ? std::string("submap") : "submap " + name;
      }
      return name;
    };
    auto names = m_model.bindings.submaps(m_bindings.draft);
    if (field != SubmapField::Active) {
      names.insert(names.begin(), "reset");
    }
    names.insert(names.begin(), "");
    StringList labels = names;
    if (field == SubmapField::Active) {
      labels.front() = i18n::tr("settings.bindings.default");
    } else {
      labels.front() =
          i18n::tr(field == SubmapField::After ? "settings.bindings.keep-submap" : "settings.bindings.choose-submap");
      labels[1] = i18n::tr("settings.bindings.previous-submap");
    }
    labels.push_back(i18n::tr("settings.bindings.new-submap"));
    auto select = ui::select({.options = std::move(labels), .controlHeight = 38, .width = 244, .height = 38});
    auto current = std::string_view(value);
    if (field == SubmapField::Action) {
      current = StringUtils::trimView(current.substr(std::string_view("submap").size()));
    }
    const auto initial = std::ranges::find(names, current);
    select->setSelectedIndexSilently(static_cast<std::size_t>(std::distance(names.begin(), initial)));
    const bool editingName = initial == names.end();
    auto name = ui::input(
        {.value = editingName ? std::string(current) : "",
         .placeholder = i18n::tr("settings.bindings.submap-name"),
         .controlHeight = 38,
         .width = 200,
         .height = 38,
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
        ButtonVariant::Ghost, 36
    );
    clear->setTooltip(i18n::tr("common.cancel"));
    auto edit = row(8);
    edit->addChild(std::move(name));
    edit->addChild(std::move(clear));
    edit->setVisible(editingName);
    select->setVisible(!editingName);
    select->setOnSelectionChanged([this, &value, names, picker, input, encode,
                                   edit = edit.get()](std::size_t i, std::string_view) {
      const bool custom = i == names.size();
      picker->setVisible(!custom);
      edit->setVisible(custom);
      value = encode(custom ? "" : names.at(i));
      if (custom) {
        m_dispatcher.setFocus(input->inputArea());
      }
      m_surface.requestLayout();
    });
    line.addChild(std::move(select));
    line.addChild(std::move(edit));
  }

  void SettingsWindow::addBindingEditor(ScrollView& body, float width) {
    auto& content = *body.content();
    addBindingFields(body, width);
    auto& behavior = optionGroup(content, i18n::tr("settings.bindings.behavior"));
    bindingFlag(behavior, i18n::tr("settings.bindings.repeat"), m_bindings.draft.repeat);

    auto section = column(6);
    auto expand = button(
        i18n::tr("settings.bindings.advanced"), m_bindings.showAdvanced ? "chevron-down" : "chevron-right",
        [this] {
          m_bindings.showAdvanced = !m_bindings.showAdvanced;
          m_pickerFocus = "binding-advanced";
          m_pickerDirty = true;
          m_surface.requestLayout();
        },
        ButtonVariant::Ghost, 36
    );
    expand->inputArea()->setTabFocusKey("binding-advanced");
    expand->setContentAlign(ButtonContentAlign::Start);
    expand->setPadding(4, 0);
    expand->setFontSize(15);
    expand->label()->setFontWeight(FontWeight::SemiBold);
    section->addChild(std::move(expand));
    if (m_pickerFocus == "binding-advanced") {
      body.requestScrollIntoView(section.get());
    }
    if (m_bindings.showAdvanced) {
      auto fields = card(3, 0);
      optionRow(*fields, i18n::tr("settings.bindings.manual"), i18n::tr("settings.bindings.manual-hint"))
          ->addChild(
              ui::toggle({
                  .checkedImmediate = activeBinding() && activeBinding()->view == BindingModal::View::Text,
                  .onChange = [this](bool manual) {
                    m_modal = BindingModal{manual ? BindingModal::View::Text : BindingModal::View::Shortcut};
                    m_pickerFocus = "binding-trigger";
                    m_pickerDirty = true;
                    m_surface.requestLayout();
                  },
              })
          );
      advancedBehavior(*fields, m_bindings.draft);
      section->addChild(std::move(fields));
    }
    content.addChild(std::move(section));
    if (m_bindings.showAdvanced) {
      auto& submaps =
          optionGroup(content, i18n::tr("settings.bindings.submaps"), i18n::tr("settings.bindings.submaps-hint"));
      auto* active =
          optionRow(submaps, i18n::tr("settings.bindings.context"), i18n::tr("settings.bindings.context-hint"));
      addSubmapChoice(*active, SubmapField::Active, m_bindings.draft.context);
      auto* after = optionRow(submaps, i18n::tr("settings.bindings.switch"), i18n::tr("settings.bindings.switch-hint"));
      addSubmapChoice(*after, SubmapField::After, m_bindings.draft.nextSubmap);
    }
  }

  void SettingsWindow::addBindingFields(ScrollView& body, float width) {
    const bool manual = activeBinding() && activeBinding()->view == BindingModal::View::Text;
    auto& group = optionGroup(*body.content(), i18n::tr("settings.bindings.shortcut"));
    auto* trigger = optionRow(
        group, i18n::tr("settings.bindings.trigger"), manual ? i18n::tr("settings.bindings.trigger-hint") : ""
    );
    if (manual) {
      auto field = [&](Flex& line, const std::string& key, std::string& value, std::string placeholder) {
        auto input = ui::input(
            {.value = value,
             .placeholder = std::move(placeholder),
             .controlHeight = 38,
             .clearButtonEnabled = true,
             .width = width,
             .height = 38,
             .onChange = [&value](const auto& next) { value = next; }}
        );
        if (key == "binding-trigger") {
          input->setOnChange([this, triggerInput = input.get()](const std::string& next) {
            m_bindings.draft.trigger = next;
            auto conflict = m_model.bindings.conflict(next, m_bindings.draft.context, m_bindings.index);
            triggerInput->setInvalid(conflict.has_value());
            clearFeedback();
            feedback(conflict.value_or(""), Notice::Warning);
          });
        }
        input->inputArea()->setTabFocusKey(key);
        line.addChild(std::move(input));
      };
      field(*trigger, "binding-trigger", m_bindings.draft.trigger, "Mod+Return");
      field(
          *optionRow(group, i18n::tr("settings.bindings.press")), "binding-press", m_bindings.draft.action,
          "window-close"
      );
      field(
          *optionRow(group, i18n::tr("settings.bindings.release")), "binding-release", m_bindings.draft.release,
          i18n::tr("settings.bindings.none")
      );
      return;
    }
    auto record = std::make_unique<KeybindRecorder>();
    record->setAllowSuper(true);
    record->setModifierPolicy(ModifierPolicy::Optional);
    record->setTabFocusKey("binding-trigger");
    record->setUnsetPlaceholder(
        m_bindings.draft.trigger.empty() ? i18n::tr("settings.bindings.record")
                                         : shortcutLabel(m_bindings.draft.trigger)
    );
    record->setRecordingPlaceholder(i18n::tr("settings.controls.press"));
    record->setSize(width, 42);
    record->setOnCommit([this, recorder = record.get()](KeyChord chord) {
      auto spec = keyChordToString(chord);
      // The toolkit records the candidate before this callback. Keep our last accepted placeholder on a conflict.
      recorder->setChord(std::nullopt);
      if (auto conflict = m_model.bindings.conflict(spec, m_bindings.draft.context, m_bindings.index)) {
        feedback(*conflict, Notice::Warning);
        return;
      }
      clearFeedback();
      feedback();
      const auto& modKey = std::get<std::string>(m_model.get("general.mod_key"));
      const std::string modifier = modKey == "Automatic" ? "Super" : modKey;
      if (auto p = spec.find(modifier + "+"); p != std::string::npos) {
        spec.replace(p, modifier.size(), "Mod");
      }
      m_bindings.draft.trigger = spec;
      recorder->setUnsetPlaceholder(shortcutLabel(spec));
    });
    trigger->addChild(std::move(record));
    auto actionField = [&](bool release, std::string& command) {
      const auto* action = findAction(actionName(command));
      const auto* key = release ? "binding-release" : "binding-press";
      auto* line = optionRow(group, i18n::tr(release ? "settings.bindings.release" : "settings.bindings.press"));
      const bool arguments =
          action && action->arguments.starts_with('<') && !command.starts_with("spawn noctalia msg ");
      const auto target = scratchpadTarget(command);
      const auto option = action ? action->toggle() : std::nullopt;
      const auto title = command.empty()  ? i18n::tr(release ? "settings.bindings.none" : "settings.bindings.choose")
          : arguments || target || option ? action->title()
                                          : actionLabel(command);
      auto choose = button(
          title, "list-details",
          [this, release] {
            m_modal = BindingModal{release ? BindingModal::View::ReleaseActions : BindingModal::View::PressActions};
            m_bindings.actionCategory = "All";
            m_pickerQuery.clear();
            m_pickerDirty = true;
            m_surface.requestLayout();
          },
          ButtonVariant::Outline, 38
      );
      choose->setContentAlign(ButtonContentAlign::Start);
      const auto* base = m_bindings.index ? m_model.bindings.defaultFor(*m_bindings.index) : nullptr;
      const bool canClear = !command.empty() && (release || !base || !base->requiresPress);
      choose->setSize(canClear ? width - 48 : width, 38);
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
              m_pickerFocus = key;
              m_pickerDirty = true;
              m_surface.requestLayout();
            },
            ButtonVariant::Ghost, 34
        );
        clear->setTooltip(i18n::tr("settings.bindings.clear-action"));
        line->addChild(std::move(clear));
      }
      if (option) {
        optionRow(group, i18n::tr(option->labelKey), i18n::tr(option->hintKey))
            ->addChild(
                ui::toggle({
                    .checkedImmediate = option->checked(command).value_or(option->defaultChecked),
                    .onChange = [&command, actionButton, toggle = *option](bool enabled) {
                      command = toggle.command(enabled);
                      actionButton->setTooltip(command);
                    },
                })
            );
      } else if (target) {
        optionRow(group, i18n::tr("settings.collections.scratchpad"))
            ->addChild(scratchpadSelect(*target, width, false, [&command](const auto& name) {
              command = scratchpadCommand(command, name);
            }));
      } else if (arguments && action->name == "submap") {
        addSubmapChoice(*optionRow(group, i18n::tr("settings.bindings.target-submap")), SubmapField::Action, command);
      } else if (arguments) {
        addActionArguments(group, *action, command, width, key);
      }
      if (m_pickerFocus == key) {
        body.requestScrollIntoView(group.children().back().get());
      }
    };
    actionField(false, m_bindings.draft.action);
    actionField(true, m_bindings.draft.release);
  }

  bool SettingsWindow::browsingActions() const {
    const auto* modal = activeBinding();
    return modal && modal->browsingActions();
  }

  void SettingsWindow::returnToBinding(const ActionInfo* action) {
    const auto* modal = activeBinding();
    const bool release = modal && modal->view == BindingModal::View::ReleaseActions;
    auto& command = release ? m_bindings.draft.release : m_bindings.draft.action;
    if (action && actionName(command) != action->name) {
      command = action->name;
      if (scratchpadTarget(command)) {
        const auto targets = m_model.scratchpadTargets();
        if (targets.size() == 1) {
          command = scratchpadCommand(command, targets.front());
        }
      } else if (action->arguments.starts_with("<name>") && action->arguments.contains(kWorkspaceIndexArg)) {
        command += " --index 1";
      }
    }
    m_modal = BindingModal{BindingModal::View::Shortcut};
    m_pickerFocus = release ? "binding-release" : "binding-press";
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

} // namespace pollen
