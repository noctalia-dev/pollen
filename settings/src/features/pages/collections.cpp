#include "features/pages/collections.h"

#include "app/config_sync.h"
#include "features/scratchpads/scratchpad_controls.h"
#include "ui/controls/select.h"
#include "ui/ui_parts.h"

#include <algorithm>

namespace pollen {
  using namespace parts;

  CollectionEditor::CollectionEditor(PageHost page, std::function<void()> closeListPicker)
      : m_page(std::move(page)), m_closeListPicker(std::move(closeListPicker)) {}

  void CollectionEditor::addPicker(Flex& content, Collection& collection) {
    auto panel = card(Style::cardPadding, Style::spaceSm);
    auto line = row(Style::spaceSm);
    if (!collection.entries.empty()) {
      StringList labels;
      for (std::size_t i = 0; i < collection.entries.size(); ++i) {
        auto label = collection.label(i);
        if (!collection.changed()) {
          label += " · " + i18n::tr("settings.controls.inherited");
        }
        labels.push_back(std::move(label));
      }
      line->addChild(
          ui::select({
              .options = std::move(labels),
              .selectedIndex = collection.selected,
              .width = std::min(330.F, m_page.layout.width - 300),
              .height = Style::controlHeight,
              .onSelectionChanged = [this, &collection](std::size_t index, std::string_view) {
                collection.selected = index;
                m_closeListPicker();
                m_page.requestBody(true);
              },
          })
      );
      addEntryActions(*line, collection, collection.selected);
    } else {
      line->addChild(text(
          i18n::tr(
              collectionKind(m_page.navigation.location().page) == CollectionKind::Scratchpads
                  ? "settings.scratchpads.implicit"
                  : "settings.collections.empty"
          ),
          Style::fontSizeBody, ColorRole::OnSurfaceVariant
      ));
    }
    line->addChild(ui::spacer());
    line->addChild(addButton(i18n::tr(collection.addKey), [this, &collection] {
      collection.add();
      m_closeListPicker();
      m_page.navigation.clearHighlight();
      m_page.requestBody(true);
    }));
    panel->addChild(std::move(line));
    if (collection.kind == CollectionKind::Scratchpads && collection.names().empty()) {
      panel->addChild(text(
          i18n::tr("settings.scratchpads.first"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant,
          FontWeight::Normal, 0
      ));
    }
    content.addChild(std::move(panel));
  }

  void CollectionEditor::addEntryActions(Flex& line, Collection& collection, std::size_t index) {
    if (page(m_page.navigation.location().page).view != PageView::Rules
        || collection.canMove(index, -1)
        || collection.canMove(index, 1)) {
      for (int delta : {-1, 1}) {
        auto move = button(
            "", delta < 0 ? "arrow-up" : "arrow-down",
            [this, &collection, index, delta] {
              collection.selected = index;
              if (collection.move(delta)) {
                m_page.config.save(ConfigSync::Backend::Umbriel);
                m_page.requestBody(true);
              }
            },
            ButtonVariant::Ghost, Style::controlHeightSm
        );
        move->setEnabled(collection.canMove(index, delta));
        move->setTooltip(
            delta < 0 ? i18n::tr("settings.collections.move-up") : i18n::tr("settings.collections.move-down")
        );
        line.addChild(std::move(move));
      }
    }
    auto del = button(
        "", "trash",
        [this, &collection, index] {
          collection.selected = index;
          remove(collection);
        },
        ButtonVariant::Ghost, Style::controlHeightSm
    );
    del->setTooltip(i18n::tr("settings.collections.remove"));
    line.addChild(std::move(del));
  }

  void CollectionEditor::remove(Collection& collection, std::string_view target) {
    if (collectionKind(m_page.navigation.location().page) == CollectionKind::Scratchpads) {
      if (!m_page.model.removeScratchpad(target)) {
        const auto name = collection.label(collection.selected);
        auto others = collection.names();
        std::erase(others, name);
        openScratchpadPrompt(
            m_page.dialogs,
            {i18n::tr("settings.scratchpads.remove", "name", name), i18n::tr("settings.scratchpads.move-remove"),
             std::move(others), [this, &collection](std::string_view next) { remove(collection, next); }}
        );
        return;
      }
    } else {
      collection.remove();
    }
    m_page.config.save(ConfigSync::Backend::Umbriel);
    m_page.requestBody(true);
  }
} // namespace pollen
