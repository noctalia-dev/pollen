#include "app/navigation.h"

#include "catalog/catalog.h"
#include "ui/ui_parts.h"

#include <utility>

namespace pollen {
  std::unique_ptr<ScrollView>
  categoryList(const Navigation& navigation, bool compact, std::function<void(Location)> open) {
    auto list = ui::scrollView({.scrollbarVisible = true, .viewportPaddingH = 0, .viewportPaddingV = 0});
    auto& content = *list->content();
    content.setAlign(FlexAlign::Stretch);
    content.setGap(Style::spaceXs);
    const auto& location = navigation.location();
    for (const auto& d : domains()) {
      auto button =
          parts::button(d.title(), d.icon, [open, id = d.id] { open({id, findPage(id) ? id : std::string{}}); });
      button->setContentAlign(ButtonContentAlign::Start);
      button->setPadding(Style::spaceSm, Style::spaceMd);
      button->setGlyphSize(Style::fontSizeTitle * 1.125F);
      if (compact) {
        button->setFontSize(Style::fontSizeCaption);
      }
      if (d.id == location.domain && !isProfilePage(location.page)) {
        button->setSelected(true);
        list->requestScrollIntoView(button.get());
      }
      content.addChild(std::move(button));
    }
    return list;
  }

  void Navigation::start(Location location) {
    resolveSection(location, {});
    m_location = std::move(location);
    m_history = {{m_location, {}}};
    m_index = 0;
  }

  void Navigation::open(Location location, std::string highlight) {
    m_query.clear();
    m_highlight = std::move(highlight);
    if (location.domain != m_location.domain) {
      m_history[m_index].expanded = std::exchange(m_expanded, {});
    }
    resolveSection(location, m_highlight);
    if (location != m_location) {
      m_history.resize(m_index + 1);
      m_history.push_back({location, {}});
      m_index = m_history.size() - 1;
    }
    m_location = std::move(location);
  }

  void Navigation::forward() {
    m_query.clear();
    show(m_index + 1);
  }

  void Navigation::show(std::size_t index) {
    const auto& visit = m_history[index];
    if (visit.location.domain != m_location.domain) {
      m_history[m_index].expanded = std::exchange(m_expanded, visit.expanded);
    }
    m_index = index;
    m_location = visit.location;
    m_highlight.clear();
  }

  void Navigation::search(std::string query) {
    m_searchBatches = 1;
    m_query = std::move(query);
    m_highlight.clear();
  }

  void Navigation::clearSearch() {
    m_query.clear();
    m_highlight.clear();
  }

  void Navigation::setExpanded(std::string_view section, bool expanded) {
    if (expanded) {
      m_expanded.insert(section);
    } else {
      m_expanded.erase(section);
    }
  }

  void Navigation::resolveSection(Location& location, std::string_view highlight) {
    m_sectionTarget = nullptr;
    const auto* page = findPage(location.page);
    if (!page) {
      return;
    }
    const auto* field = highlight.empty() ? nullptr : &setting(highlight);
    if (page->inlineSection()) {
      m_sectionTarget = page;
      if (findPage(location.domain)) {
        location.page = location.domain;
      } else {
        location.page.clear();
      }
      if (!field || !field->essential) {
        m_expanded.insert(page->id);
      }
    } else if (page->extra == PageExtra::BarManager && field && !field->essential && field->control != Control::List) {
      m_expanded.insert(page->id);
    }
  }
} // namespace pollen
