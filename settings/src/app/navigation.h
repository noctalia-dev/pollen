#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class ScrollView;

namespace pollen {
  struct Page;

  struct Location {
    std::string domain, page;
    bool operator==(const Location&) const = default;
  };

  // Where the user is: the open category or page, the search, and the way back.
  class Navigation {
  public:
    const Location& location() const { return m_location; }
    // The category's own screen, which has no breadcrumb.
    bool atCategory() const { return m_location.page.empty() || m_location.page == m_location.domain; }
    // The setting a link or search result points at.
    const std::string& highlight() const { return m_highlight; }
    void setHighlight(std::string settingId) { m_highlight = std::move(settingId); }
    void clearHighlight() { m_highlight.clear(); }

    // Starts a new history at `location`.
    void start(Location location);
    void open(Location location, std::string highlight);
    bool canGoBack() const { return m_index > 0; }
    bool canGoForward() const { return m_index + 1 < m_history.size(); }
    void back() { show(m_index - 1); }
    void forward();

    const std::string& query() const { return m_query; }
    void search(std::string query);
    void clearSearch();
    // Result batches to show, which grow on request.
    std::size_t searchBatches() const { return m_searchBatches; }
    void showMoreResults() { ++m_searchBatches; }

    bool isExpanded(std::string_view section) const { return m_expanded.contains(section); }
    void setExpanded(std::string_view section, bool expanded);
    // The section of a category a link opened, until it was scrolled into view.
    const Page* sectionTarget() const { return m_sectionTarget; }
    void clearSectionTarget() { m_sectionTarget = nullptr; }

  private:
    struct Visit {
      Location location;
      std::unordered_set<std::string_view> expanded; // As left, for returning from another category.
    };

    // Sections without a page of their own open their category instead.
    void resolveSection(Location& location, std::string_view highlight);
    void show(std::size_t index);

    Location m_location;
    std::vector<Visit> m_history;
    std::size_t m_index = 0;
    std::string m_highlight, m_query;
    std::size_t m_searchBatches = 1;
    std::unordered_set<std::string_view> m_expanded; // Views of page IDs in the catalog.
    const Page* m_sectionTarget = nullptr;
  };

  std::unique_ptr<ScrollView>
  categoryList(const Navigation& navigation, bool compact, const std::function<void(Location)>& open);
} // namespace pollen
