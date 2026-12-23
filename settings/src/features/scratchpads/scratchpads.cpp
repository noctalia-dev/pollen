#include "app/settings_window.h"
#include "features/scratchpads/scratchpad_prompt.h"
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
    if (collectionKind(m_navigation.location().page) == CollectionKind::Scratchpads) {
      if (!m_model.removeScratchpad(target)) {
        const auto name = collection.label(collection.selected);
        auto others = collection.names();
        std::erase(others, name);
        openScratchpadPrompt(
            m_dialogs,
            {i18n::tr("settings.scratchpads.remove", "name", name), i18n::tr("settings.scratchpads.move-remove"),
             std::move(others), [this, &collection](std::string_view next) { removeEntry(collection, next); }}
        );
        return;
      }
    } else {
      collection.remove();
    }
    m_config.save(ConfigSync::Backend::Umbriel);
    requestBody(true);
  }

  void SettingsWindow::removeKeybind(std::size_t index, std::string_view target) {
    const bool reset = !m_model.keybinds.isDefault(index) && m_model.keybinds.hasDefault(index);
    if (!m_model.restoreKeybind(index, target)) {
      openScratchpadPrompt(
          m_dialogs,
          {i18n::tr("settings.scratchpads.restore"), i18n::tr("settings.window.restore-default"),
           m_model.scratchpadTargets(), [this, index](std::string_view next) { removeKeybind(index, next); }}
      );
      return;
    }
    requestBody(true);
    if (m_config.save(ConfigSync::Backend::Umbriel)) {
      feedback(i18n::tr(reset ? "settings.keybinds.restored" : "settings.keybinds.removed"), Notice::Success);
    }
  }

} // namespace pollen
