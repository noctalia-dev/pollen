#include "controls/ui_parts.h"
#include "core/input/key_chord.h"
#include "i18n/i18n.h"
#include "ui/controls/input.h"
#include "ui/controls/keybind_recorder.h"
#include "ui/controls/select.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "util/string_utils.h"
#include "window/settings_window.h"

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
    auto input = std::make_unique<Input>();
    input->setPlaceholder(i18n::tr("settings.bindings.filter"));
    input->setValue(m_bindingFilter);
    input->setFlexGrow(1);
    input->setControlHeight(38);
    input->inputArea()->setTabFocusKey("binding-filter");
    input->setOnChange([this](const std::string& v) {
      m_bindingFilter = v;
      requestBody(true);
    });
    filter->addChild(std::move(input));
    std::vector<std::string> groups{"All",     "Apps",       "Media & brightness", "Focus",      "Move & size",
                                    "Windows", "Workspaces", "Overview",           "Scratchpad", "Screencasting",
                                    "System"};
    auto group = std::make_unique<Select>();
    group->setOptions(optionLabels(groups));
    group->setSize(200, 38);
    group->setSelectedIndexSilently(
        static_cast<std::size_t>(std::distance(groups.begin(), std::ranges::find(groups, m_bindingGroup)))
    );
    group->setOnSelectionChanged([this, groups](std::size_t i, std::string_view) {
      m_bindingGroup = groups.at(i);
      requestBody(true);
    });
    filter->addChild(std::move(group));
    introduction->addChild(std::move(filter));
    content.addChild(std::move(introduction));

    const auto overlaps = m_model.bindings.overlaps(std::get<std::string>(m_model.get("general.mod_key")));
    auto list = card(5, 0);
    std::size_t matches = 0;
    for (std::size_t i = 0; i < m_model.bindings.items().size(); ++i) {
      const auto& binding = m_model.bindings.items()[i];
      if (m_bindingGroup != "All" && bindingGroup(binding) != m_bindingGroup) {
        continue;
      }
      if (!bindingMatches(binding, m_bindingFilter)) {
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
        details += " · " + i18n::tr("settings.bindings.default");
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
      if (isDefault) {
        list->addChild(std::move(line));
        continue;
      }
      const bool reset = m_model.bindings.hasDefault(i);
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
    m_bindingIndex = index;
    m_bindingDraft = index ? m_model.bindings.items().at(*index) : Binding{};
    m_showSubmaps = !m_bindingDraft.context.empty() || !m_bindingDraft.nextSubmap.empty();
    m_bindingView = BindingView::Shortcut;
    m_pickerFocus = editingDefaultBinding() ? "binding-press" : "binding-trigger";
    m_dispatcher.stashTabFocus();
    m_dispatcher.setFocus(nullptr);
    clearFeedback();
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::saveBinding() {
    if (const auto error = m_model.bindings.validate(m_bindingDraft, m_bindingIndex)) {
      feedback(*error, Notice::Warning);
      return;
    }
    if (auto error = m_model.scratchpadBindingError(m_bindingDraft)) {
      feedback(*error, Notice::Warning);
      return;
    }
    m_model.bindings.save(m_bindingDraft, m_bindingIndex);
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
      line->setPadding(10, 14);
      line->addChild(copyBlock(title, detail, 14));
      auto* result = line.get();
      group.addChild(std::move(line));
      return result;
    }

    auto optionGroup(Flex& content, std::string_view title, std::unique_ptr<Button> accessory = nullptr) {
      auto section = column(6);
      auto heading = row(10);
      heading->addChild(text(title, 15, ColorRole::Primary, FontWeight::SemiBold));
      if (accessory) {
        heading->addChild(ui::spacer());
        heading->addChild(std::move(accessory));
      }
      section->addChild(std::move(heading));
      auto group = card(3, 0);
      auto* result = group.get();
      section->addChild(std::move(group));
      content.addChild(std::move(section));
      return result;
    }

    void
    addActionArguments(Flex& group, const ActionInfo& action, std::string& command, float width, std::string_view key) {
      const auto args = StringUtils::trimView(std::string_view(command).substr(action.name.size()));
      // Only a plain workspace index fits a stepper. Keep names and extra flags intact.
      if (action.arguments.contains("--index <1-64>") && args.starts_with("--index ")) {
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

    void behaviorFields(Flex& content, Binding& draft) {
      auto& behavior = *optionGroup(content, i18n::tr("settings.bindings.behavior"));
      auto flag = [&](std::string_view title, std::string_view detail, bool& value) {
        optionRow(behavior, title, detail)
            ->addChild(ui::toggle({.checkedImmediate = value, .onChange = [&value](bool next) { value = next; }}));
      };
      flag(i18n::tr("settings.bindings.repeat"), {}, draft.repeat);
      optionRow(behavior, i18n::tr("settings.bindings.cooldown"), i18n::tr("settings.bindings.cooldown-hint"))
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
      flag(i18n::tr("settings.bindings.locked"), {}, draft.allowLocked);
      flag(i18n::tr("settings.bindings.inhibited"), i18n::tr("settings.bindings.inhibited-hint"), draft.allowInhibited);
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
    auto names = m_model.bindings.submaps(m_bindingDraft);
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

  void SettingsWindow::addBindingSubmaps(ScrollView& body) {
    auto section = column(6);
    auto fields = card(3, 0);
    auto expand = button(
        i18n::tr("settings.bindings.submaps"), m_showSubmaps ? "chevron-down" : "chevron-right", {},
        ButtonVariant::Ghost, 36
    );
    expand->setContentAlign(ButtonContentAlign::Start);
    expand->setPadding(4, 0);
    expand->setFontSize(15);
    expand->label()->setFontWeight(FontWeight::SemiBold);
    expand->setOnClick([this, &body, group = fields.get(), header = expand.get()] {
      m_showSubmaps = !m_showSubmaps;
      header->setGlyph(m_showSubmaps ? "chevron-down" : "chevron-right");
      group->setVisible(m_showSubmaps);
      if (m_showSubmaps) {
        body.requestScrollIntoView(group);
      }
      m_surface.requestLayout();
    });
    section->addChild(std::move(expand));
    section->addChild(
        text(i18n::tr("settings.bindings.submaps-hint"), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0)
    );
    if (!editingDefaultBinding()) {
      auto* active =
          optionRow(*fields, i18n::tr("settings.bindings.context"), i18n::tr("settings.bindings.context-hint"));
      addSubmapChoice(*active, SubmapField::Active, m_bindingDraft.context);
    }
    auto* after = optionRow(*fields, i18n::tr("settings.bindings.switch"), i18n::tr("settings.bindings.switch-hint"));
    addSubmapChoice(*after, SubmapField::After, m_bindingDraft.nextSubmap);
    fields->setVisible(m_showSubmaps);
    section->addChild(std::move(fields));
    body.content()->addChild(std::move(section));
  }

  void SettingsWindow::addBindingFields(Flex& content, float width) {
    const bool manual = m_bindingView == BindingView::Text;
    auto toggle = button(
        i18n::tr(manual ? "settings.bindings.use-picker" : "settings.bindings.manual"), manual ? "keyboard" : "code",
        [this, manual] {
          m_bindingView = manual ? BindingView::Shortcut : BindingView::Text;
          m_pickerFocus = editingDefaultBinding() ? "binding-press" : "binding-trigger";
          m_pickerDirty = true;
          m_surface.requestLayout();
        },
        ButtonVariant::Ghost, 30
    );
    auto& group = *optionGroup(content, i18n::tr("settings.bindings.shortcut"), std::move(toggle));
    const bool fixed = editingDefaultBinding();
    auto* trigger = optionRow(
        group, i18n::tr("settings.bindings.trigger"),
        i18n::tr(
            fixed        ? "settings.bindings.default-trigger"
                : manual ? "settings.bindings.trigger-hint"
                         : "settings.bindings.record-hint"
        )
    );
    if (fixed) {
      trigger->addChild(text(shortcutLabel(m_bindingDraft.trigger), 14, ColorRole::OnSurface, FontWeight::SemiBold));
    }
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
            m_bindingDraft.trigger = next;
            auto conflict = m_model.bindings.conflict(next, m_bindingDraft.context, m_bindingIndex);
            triggerInput->setInvalid(conflict.has_value());
            clearFeedback();
            feedback(conflict.value_or(""), Notice::Warning);
          });
        }
        input->inputArea()->setTabFocusKey(key);
        line.addChild(std::move(input));
      };
      if (!fixed) {
        field(*trigger, "binding-trigger", m_bindingDraft.trigger, "Mod+Return");
      }
      field(
          *optionRow(group, i18n::tr("settings.bindings.press")), "binding-press", m_bindingDraft.action, "window-close"
      );
      field(
          *optionRow(group, i18n::tr("settings.bindings.release")), "binding-release", m_bindingDraft.release,
          i18n::tr("settings.bindings.none")
      );
      return;
    }
    if (!fixed) {
      auto record = std::make_unique<KeybindRecorder>();
      record->setAllowSuper(true);
      record->setModifierPolicy(ModifierPolicy::Optional);
      record->setTabFocusKey("binding-trigger");
      record->setUnsetPlaceholder(
          m_bindingDraft.trigger.empty() ? i18n::tr("settings.bindings.record") : shortcutLabel(m_bindingDraft.trigger)
      );
      record->setRecordingPlaceholder(i18n::tr("settings.controls.press"));
      record->setSize(width, 42);
      record->setOnCommit([this, recorder = record.get()](KeyChord chord) {
        auto spec = keyChordToString(chord);
        // The toolkit records the candidate before this callback. Keep our last accepted placeholder on a conflict.
        recorder->setChord(std::nullopt);
        if (auto conflict = m_model.bindings.conflict(spec, m_bindingDraft.context, m_bindingIndex)) {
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
        m_bindingDraft.trigger = spec;
        recorder->setUnsetPlaceholder(shortcutLabel(spec));
      });
      trigger->addChild(std::move(record));
    }
    auto actionField = [&](bool release, std::string& command) {
      const auto* action = findAction(actionName(command));
      const auto* key = release ? "binding-release" : "binding-press";
      auto* line = optionRow(group, i18n::tr(release ? "settings.bindings.release" : "settings.bindings.press"));
      const bool arguments =
          action && action->arguments.starts_with('<') && !command.starts_with("spawn noctalia msg ");
      const auto target = scratchpadTarget(command);
      const auto title = command.empty() ? i18n::tr(release ? "settings.bindings.none" : "settings.bindings.choose")
                                         : actionLabel(arguments || target ? action->name : command);
      auto choose = button(
          title, "list-details",
          [this, release] {
            m_bindingView = release ? BindingView::ReleaseActions : BindingView::PressActions;
            m_actionCategory = "All";
            m_pickerQuery.clear();
            m_pickerDirty = true;
            m_surface.requestLayout();
          },
          ButtonVariant::Outline, 38
      );
      choose->setContentAlign(ButtonContentAlign::Start);
      const auto* base = m_bindingIndex ? m_model.bindings.defaultFor(*m_bindingIndex) : nullptr;
      const bool canClear = !command.empty() && (release || !base || !base->requiresPress);
      choose->setSize(canClear ? width - 48 : width, 38);
      choose->inputArea()->setTabFocusKey(key);
      if (!command.empty()) {
        choose->setTooltip(command);
      }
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
      if (target) {
        optionRow(group, i18n::tr("settings.collections.scratchpad"))
            ->addChild(scratchpadSelect(*target, width, false, [&command](const auto& name) {
              command = scratchpadCommand(command, name);
            }));
      } else if (arguments && action->name == "submap") {
        addSubmapChoice(*optionRow(group, i18n::tr("settings.bindings.target-submap")), SubmapField::Action, command);
      } else if (arguments) {
        addActionArguments(group, *action, command, width, key);
      }
    };
    actionField(false, m_bindingDraft.action);
    actionField(true, m_bindingDraft.release);
  }

  float SettingsWindow::bindingDialogHeight() const { return std::min(static_cast<float>(m_height) - 48, 850.F); }

  void SettingsWindow::addBindingEditor(Box& dialog) {
    const float w = dialog.width() - 44, h = dialog.height();
    auto footer = row(9);
    footer->setSize(w, 44);
    footer->addChild(ui::spacer());
    footer->addChild(button(i18n::tr("common.cancel"), "", [this] { closePicker(); }, ButtonVariant::Outline, 38));
    auto save =
        button(i18n::tr("settings.bindings.save"), "check", [this] { saveBinding(); }, ButtonVariant::Primary, 38);
    save->setTooltip(i18n::tr("settings.bindings.save-hint"));
    footer->addChild(std::move(save));

    auto body = std::make_unique<ScrollView>();
    body->setScrollbarVisible(true);
    body->setSize(w + 12, h - 128);
    auto& content = *body->content();
    content.setAlign(FlexAlign::Stretch);
    content.setPadding(0, 10, 4, 2);
    content.setGap(22);
    addBindingFields(content, std::min(380.F, w * .60F));
    behaviorFields(content, m_bindingDraft);
    addBindingSubmaps(*body);
    place(dialog, std::move(body), 20, 58);
    place(dialog, dividerLine(w), 22, h - 64);
    place(dialog, std::move(footer), 22, h - 54);
  }

  bool SettingsWindow::browsingActions() const {
    return m_bindingView == BindingView::PressActions || m_bindingView == BindingView::ReleaseActions;
  }

  void SettingsWindow::returnToBinding(const ActionInfo* action) {
    const bool release = m_bindingView == BindingView::ReleaseActions;
    auto& command = release ? m_bindingDraft.release : m_bindingDraft.action;
    if (action && actionName(command) != action->name) {
      command = action->name;
      if (scratchpadTarget(command)) {
        const auto targets = m_model.scratchpadTargets();
        if (targets.size() == 1) {
          command = scratchpadCommand(command, targets.front());
        }
      } else if (action->arguments.starts_with("<name>") && action->arguments.contains("--index <1-64>")) {
        command += " --index 1";
      }
    }
    m_bindingView = BindingView::Shortcut;
    m_pickerFocus = release ? "binding-release" : "binding-press";
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::addActionPicker(Box& dialog) {
    const float w = dialog.width() - 32;
    auto filter = row(8);
    filter->setSize(w, 40);
    auto refresh = [this] {
      m_pickerResultsDirty = true;
      m_surface.requestLayout();
    };
    auto search = ui::input({
        .out = &m_pickerSearch,
        .value = m_pickerQuery,
        .placeholder = i18n::tr("settings.bindings.search-actions"),
        .controlHeight = 38,
        .clearButtonEnabled = true,
        .flexGrow = 1,
        .onChange =
            [this, refresh](const auto& query) {
              m_pickerQuery = query;
              refresh();
            },
        .onSubmit =
            [this](const auto&) {
              auto matches = matchingActions(m_pickerQuery, m_actionCategory);
              if (!matches.empty()) {
                returnToBinding(matches.front());
              }
            },
    });
    search->setSubmitOnEnter(true);
    filter->addChild(std::move(search));
    StringList groups{"All"};
    for (const auto& action : actions()) {
      if (!std::ranges::contains(groups, action.group)) {
        groups.push_back(action.group);
      }
    }
    filter->addChild(
        ui::select({
            .options = optionLabels(groups),
            .selectedIndex =
                static_cast<std::size_t>(std::distance(groups.begin(), std::ranges::find(groups, m_actionCategory))),
            .controlHeight = 38,
            .width = 180,
            .height = 38,
            .onSelectionChanged = [this, groups, refresh](std::size_t i, std::string_view) {
              m_actionCategory = groups.at(i);
              refresh();
            },
        })
    );
    place(dialog, std::move(filter), 16, 62);

    auto results = std::make_unique<ScrollView>();
    results->setSize(w, dialog.height() - 121);
    results->setScrollbarVisible(true);
    results->setReserveScrollbarGutter(true);
    results->content()->setAlign(FlexAlign::Stretch);
    results->content()->setPadding(2);
    m_pickerResults = place(dialog, std::move(results), 16, 110);
    refreshActionResults();
  }

  void SettingsWindow::refreshActionResults() {
    m_pickerResultsDirty = false;
    auto& list = *m_pickerResults->content();
    while (!list.children().empty()) {
      list.removeChild(list.children().back().get());
    }
    auto colors = Button::defaultPalette(ButtonVariant::Ghost);
    colors.hover.label = colorSpecFromRole(ColorRole::OnPrimary);
    for (const auto* action : matchingActions(m_pickerQuery, m_actionCategory)) {
      auto item = ui::button({
          .contentAlign = ButtonContentAlign::Start,
          .variant = ButtonVariant::Ghost,
          .customPalette = colors,
          .paddingV = 9,
          .paddingH = 10,
          .gap = 4,
          .onClick = [this, action] { returnToBinding(action); },
      });
      item->setTabStop(true);
      // Button animates the foreground of its direct label children with the fill.
      item->setDirection(FlexDirection::Vertical);
      item->setAlign(FlexAlign::Stretch);
      item->addChild(text(actionLabel(action->name), 14, ColorRole::OnSurface, FontWeight::SemiBold, 0));
      item->addChild(text(optionLabel(action->group), 13));
      item->setTooltip(action->name);
      list.addChild(std::move(item));
    }
    if (list.children().empty()) {
      list.addChild(text(i18n::tr("settings.bindings.no-actions"), 14, ColorRole::OnSurfaceVariant));
    }
    m_pickerResults->requestScrollToOffset(0);
  }
} // namespace pollen
