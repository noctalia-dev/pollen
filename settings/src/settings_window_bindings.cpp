#include "core/input/key_chord.h"
#include "settings_window.h"
#include "ui/controls/input.h"
#include "ui/controls/keybind_recorder.h"
#include "ui/controls/select.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "ui_parts.h"

#include <algorithm>
#include <format>
#include <ranges>

namespace pollen {
  using namespace parts;
  void SettingsWindow::addBindings(Flex& content) {
    auto introduction = card(13, 9);
    auto heading = row(10);
    heading->addChild(copyBlock(
        "Bindings", std::format("{} bindings · Mod is the compositor modifier.", m_model.bindings.items().size()), 16
    ));
    heading->addChild(button("Add binding", "plus", [this] { editBinding(std::nullopt); }, ButtonVariant::Primary, 42));
    introduction->addChild(std::move(heading));
    auto filter = row(9);
    auto input = std::make_unique<Input>();
    input->setPlaceholder("Filter by action or key");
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
    group->setOptions(groups);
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
        divider(*list);
      }
      auto line = row(10);
      line->setPadding(10, 11);
      line->addChild(icon(
          binding.trigger.contains("Wheel") || binding.trigger.contains("Mouse") ? "mouse" : "keyboard", 18,
          ColorRole::OnSurfaceVariant
      ));
      auto copy = copyBlock(
          bindingLabel(binding),
          (binding.context.empty() ? std::string{} : "Submap " + binding.context + " · ")
              + (binding.action.empty() ? binding.release : binding.action),
          14
      );
      line->addChild(std::move(copy));
      auto key = column(3);
      key->setRadius(7);
      key->setPadding(8, 10);
      key->setFill(colorSpecFromRole(ColorRole::SurfaceContainer));
      key->setSize(std::min(228.F, m_contentWidth * .36F), 0);
      key->addChild(text(binding.trigger, 13, ColorRole::OnSurface, FontWeight::Medium, 0));
      line->addChild(std::move(key));
      auto edit = button("", "edit", [this, i] { editBinding(i); }, ButtonVariant::Ghost, 34);
      edit->setTooltip("Edit binding");
      edit->setSize(34, 34);
      line->addChild(std::move(edit));
      auto remove = button(
          "", "trash",
          [this, i] {
            m_model.bindings.remove(i);
            requestBody(true);
            feedback("Binding removed.");
          },
          ButtonVariant::Ghost, 34
      );
      remove->setSize(34, 34);
      remove->setTooltip("Remove binding");
      line->addChild(std::move(remove));
      list->addChild(std::move(line));
    }
    if (matches == 0) {
      list->setPadding(18);
      list->addChild(text("No bindings match.", 15, ColorRole::OnSurface, FontWeight::SemiBold));
      list->addChild(
          text("Try a different filter, or add a new binding.", 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0)
      );
    }
    content.addChild(std::move(list));
    auto note = card(12, 6);
    note->addChild(text("Application shortcuts", 15, ColorRole::OnSurface, FontWeight::SemiBold));
    note->addChild(text(
        "Application-owned global shortcuts are separate from compositor bindings. Desktop panel navigation keys are "
        "configured separately.",
        13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
    ));
    note->addChild(button(
        "Desktop navigation keys", "keyboard", [this] { navigate({"input", "navigation-keys"}); },
        ButtonVariant::Outline, 36
    ));
    content.addChild(std::move(note));
  }

  void SettingsWindow::editBinding(std::optional<std::size_t> index) {
    m_editBinding = true;
    m_bindingIndex = index;
    m_bindingDraft = index ? m_model.bindings.items().at(*index) : Binding{};
    m_browseActions = false;
    m_highlight.clear();
    m_message.clear();
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::cancelBinding() {
    m_editBinding = false;
    m_bindingIndex.reset();
    m_browseActions = false;
    m_chromeDirty = true;
    requestBody();
  }
  void SettingsWindow::bindingEditor(Flex& content) {
    addTitle(
        content, "KEYBOARD SHORTCUTS", m_bindingIndex ? "Edit binding" : "Add binding",
        "Assign an action to a keyboard chord, modifier tap, or modified mouse / wheel input."
    );
    auto fieldCard = card(14, 12);
    auto field = [&](std::string_view title, std::string_view description, std::string& value,
                     std::string_view placeholder = "") -> Input* {
      auto box = column(7);
      box->addChild(copyBlock(title, description, 14));
      auto input = std::make_unique<Input>();
      input->setValue(value);
      input->setPlaceholder(placeholder);
      input->setControlHeight(40);
      auto* ptr = input.get();
      input->setOnChange([&value](const std::string& v) { value = v; });
      box->addChild(std::move(input));
      fieldCard->addChild(std::move(box));
      return ptr;
    };
    auto* trigger = field(
        "Trigger", "For example Mod+Return, Mod, Mod+WheelUp, or XF86AudioMute.", m_bindingDraft.trigger, "Mod+…"
    );
    auto triggerRow = row(8);
    auto recorder = std::make_unique<KeybindRecorder>();
    recorder->setAllowSuper(true);
    recorder->setModifierPolicy(ModifierPolicy::Optional);
    recorder->setUnsetPlaceholder("Record keyboard chord");
    recorder->setRecordingPlaceholder("Press keys…");
    recorder->setSize(250, 38);
    recorder->setOnCommit([this, trigger](KeyChord chord) {
      auto spec = keyChordToString(chord);
      if (auto p = spec.find("Super"); p != std::string::npos) {
        spec.replace(p, 5, "Mod");
      }
      m_bindingDraft.trigger = spec;
      trigger->setValue(spec);
    });
    triggerRow->addChild(std::move(recorder));
    triggerRow->addChild(text(
        "Mouse and modifier-only triggers can be entered above.", 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
    ));
    fieldCard->addChild(std::move(triggerRow));
    auto* action = field(
        "Press action", "Choose an Umbriel action or use spawn followed by an application command.",
        m_bindingDraft.action, "window-close"
    );
    auto browse = button(
        m_browseActions ? "Hide action catalog" : "Browse actions", m_browseActions ? "chevron-up" : "list-details",
        [this] {
          m_browseActions = !m_browseActions;
          requestBody(true);
        },
        ButtonVariant::Outline, 38
    );
    fieldCard->addChild(std::move(browse));
    if (m_browseActions) {
      std::vector<std::string> categories;
      for (const auto& a : actions()) {
        if (!std::ranges::contains(categories, a.group)) {
          categories.push_back(a.group);
        }
      }
      auto categoriesControl = std::make_unique<Select>();
      categoriesControl->setOptions(categories);
      if (!std::ranges::contains(categories, m_actionCategory)) {
        m_actionCategory = categories.front();
      }
      categoriesControl->setSelectedIndexSilently(
          static_cast<std::size_t>(std::distance(categories.begin(), std::ranges::find(categories, m_actionCategory)))
      );
      categoriesControl->setControlHeight(38);
      categoriesControl->setOnSelectionChanged([this, categories](std::size_t i, std::string_view) {
        m_actionCategory = categories.at(i);
        requestBody(true);
      });
      fieldCard->addChild(std::move(categoriesControl));
      // A compact drop-down is scoped to one action group. The exact action and
      // documented argument syntax remain visible in the editable field.
      std::vector<ActionInfo> candidates;
      std::vector<std::string> labels;
      for (const auto& a : actions()) {
        if (a.group == m_actionCategory) {
          candidates.push_back(a);
          labels.push_back(a.name);
        }
      }
      if (!candidates.empty()) {
        auto select = std::make_unique<Select>();
        select->setOptions(labels);
        select->setPlaceholder("Choose an action");
        select->setControlHeight(40);
        auto help = text(
            "Select an action to see its argument syntax.", 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
        );
        auto* helpPtr = help.get();
        select->setOnSelectionChanged([this, candidates, action, helpPtr](std::size_t i, std::string_view) {
          const auto& a = candidates.at(i);
          m_bindingDraft.action = a.name;
          action->setValue(a.name);
          helpPtr->setText(a.description + (a.arguments.empty() ? "" : " · Arguments: " + a.arguments));
        });
        fieldCard->addChild(std::move(select));
        fieldCard->addChild(std::move(help));
      }
    }
    if (m_showAdvanced) {
      field(
          "Release action", "Optional action when the keys or mouse button are released.", m_bindingDraft.release,
          "No release action"
      );
      field("Submap context", "Leave empty for the default context.", m_bindingDraft.context, "Default");
      field(
          "Switch to submap", "Optional transition after the action, or reset.", m_bindingDraft.nextSubmap,
          "No transition"
      );
      auto toggleField = [&](std::string_view title, bool& v) {
        auto line = row(10);
        line->addChild(text(title, 14, ColorRole::OnSurface, FontWeight::Medium, 0));
        spacer(*line);
        auto t = std::make_unique<Toggle>();
        t->setCheckedImmediate(v);
        t->setOnChange([&v](bool b) { v = b; });
        line->addChild(std::move(t));
        fieldCard->addChild(std::move(line));
      };
      toggleField("Repeat while held", m_bindingDraft.repeat);
      toggleField("Allow when locked", m_bindingDraft.allowLocked);
      toggleField("Allow when shortcuts are inhibited", m_bindingDraft.allowInhibited);
      auto cooldown = row(12);
      cooldown->addChild(text("Cooldown", 14));
      spacer(*cooldown);
      auto stepper = std::make_unique<Stepper>();
      stepper->setRange(0, 3600000);
      stepper->setStep(50);
      stepper->setValue(m_bindingDraft.cooldownMs);
      stepper->setValueSuffix(" ms");
      stepper->setOnValueChanged([this](int n) { m_bindingDraft.cooldownMs = n; });
      cooldown->addChild(std::move(stepper));
      fieldCard->addChild(std::move(cooldown));
    }
    content.addChild(std::move(fieldCard));
    auto commands = row(8);
    spacer(*commands);
    commands->addChild(button("Cancel", "x", [this] { cancelBinding(); }, ButtonVariant::Outline, 42));
    commands->addChild(button(
        "Save binding", "check",
        [this] {
          if (auto err = m_model.bindings.validate(m_bindingDraft, m_bindingIndex)) {
            feedback(*err);
            return;
          }
          m_model.bindings.save(m_bindingDraft, m_bindingIndex);
          cancelBinding();
          feedback("Binding saved in this preview.");
        },
        ButtonVariant::Primary, 42
    ));
    content.addChild(std::move(commands));
  }

} // namespace pollen
