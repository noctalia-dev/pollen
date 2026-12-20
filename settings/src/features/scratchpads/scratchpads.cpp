#include "app/settings_window.h"
#include "i18n/i18n.h"
#include "ui/controls/select.h"
#include "ui/ui_parts.h"

#include <algorithm>

namespace pollen {
  using namespace parts;

  std::unique_ptr<Node> SettingsWindow::scratchpadSelect(
      std::string_view current, float width, bool optional, std::function<void(const std::string&)> onChange
  ) {
    auto names = m_model.scratchpadTargets();
    StringList labels = names;
    if (names.front() == "default") {
      labels.front() = i18n::tr("settings.keybinds.default");
    }
    if (optional) {
      names.insert(names.begin(), "");
      labels.insert(labels.begin(), i18n::tr("settings.keybinds.none"));
    }
    const auto it = std::ranges::find(names, current);
    auto select = ui::select(
        {.options = std::move(labels),
         .placeholder = i18n::tr("settings.scratchpads.choose"),
         .controlHeight = Style::controlHeight,
         .width = width,
         .height = Style::controlHeight,
         .onSelectionChanged = [names, onChange = std::move(onChange)](std::size_t i, std::string_view) {
           onChange(names.at(i));
         }}
    );
    if (it == names.end()) {
      select->clearSelection();
    } else {
      select->setSelectedIndexSilently(static_cast<std::size_t>(it - names.begin()));
    }
    return select;
  }

  void SettingsWindow::removeEntry(Collection& collection, std::string_view target) {
    if (collectionKind(m_location.page) == CollectionKind::Scratchpads) {
      if (!m_model.removeScratchpad(target)) {
        const auto name = collection.label(collection.selected);
        auto others = collection.names();
        std::erase(others, name);
        chooseScratchpad(
            {i18n::tr("settings.scratchpads.remove", "name", name), i18n::tr("settings.scratchpads.move-remove"),
             std::move(others), [this, &collection](std::string_view next) { removeEntry(collection, next); }}
        );
        return;
      }
    } else {
      collection.remove();
    }
    syncConfig(Backend::Umbriel, Operation::Save);
    requestBody(true);
  }

  void SettingsWindow::removeKeybind(std::size_t index, std::string_view target) {
    const bool reset = !m_model.keybinds.isDefault(index) && m_model.keybinds.hasDefault(index);
    if (!m_model.restoreKeybind(index, target)) {
      chooseScratchpad(
          {i18n::tr("settings.scratchpads.restore"), i18n::tr("settings.window.restore-default"),
           m_model.scratchpadTargets(), [this, index](std::string_view next) { removeKeybind(index, next); }}
      );
      return;
    }
    requestBody(true);
    if (syncConfig(Backend::Umbriel, Operation::Save)) {
      feedback(i18n::tr(reset ? "settings.keybinds.restored" : "settings.keybinds.removed"), Notice::Success);
    }
  }

  void SettingsWindow::chooseScratchpad(ScratchpadPrompt prompt) {
    m_modal = std::move(prompt);
    m_dispatcher.stashTabFocus();
    m_dispatcher.setFocus(nullptr);
    m_pickerFocus = "scratchpad-cancel";
    m_pickerDirty = true;
    m_surface.requestLayout();
  }

  void SettingsWindow::addScratchpadPicker(Box& dialog) {
    auto& prompt = *activeScratchpadPrompt();
    const float width = dialog.width() - 40;
    auto body = column(Style::spaceMd);
    body->setSize(width, 0);
    body->addChild(text(prompt.message, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Normal, 3));
    auto choice = ui::select(
        {.options = prompt.targets,
         .selectedIndex = prompt.selected,
         .controlHeight = Style::controlHeight,
         .width = width,
         .height = Style::controlHeight,
         .onSelectionChanged = [this](std::size_t i, std::string_view) {
           if (auto* active = activeScratchpadPrompt()) {
             active->selected = i;
           }
         }}
    );
    body->addChild(std::move(choice));
    place(dialog, std::move(body), 20, 66);

    auto buttons = row(Style::spaceSm);
    buttons->setSize(width, Style::controlHeight);
    buttons->addChild(ui::spacer());
    auto cancel =
        button(i18n::tr("common.cancel"), "", [this] { closePicker(); }, ButtonVariant::Outline, Style::controlHeight);
    cancel->inputArea()->setTabFocusKey("scratchpad-cancel");
    buttons->addChild(std::move(cancel));
    buttons->addChild(button(
        prompt.confirm, "check",
        [this] {
          if (auto* active = activeScratchpadPrompt()) {
            auto selection = std::move(*active);
            closePicker();
            selection.accept(selection.targets.at(selection.selected));
          }
        },
        ButtonVariant::Primary, Style::controlHeight
    ));
    place(dialog, std::move(buttons), 20, dialog.height() - 58);
  }
} // namespace pollen
