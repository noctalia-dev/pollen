#include "app/navigation.h"

#include "catalog/catalog.h"

#include <utility>

namespace pollen {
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
      location.page.clear();
      if (!field || !field->essential) {
        m_expanded.insert(page->id);
      }
    } else if (page->extra == PageExtra::BarManager && field && !field->essential && field->control != Control::List) {
      m_expanded.insert(page->id);
    }
  }
} // namespace pollen
