#include "shell/launcher/launcher_categories.h"

#include "shell/launcher/launcher_pins.h"

#include <algorithm>
#include <iterator>
#include <tuple>
#include <utility>

namespace {

  std::optional<std::size_t> indexOf(const std::vector<LauncherCategory>& categories, std::string_view label) {
    const auto it = std::ranges::find(categories, label, &LauncherCategory::label);
    return it != categories.end() ? std::optional(static_cast<std::size_t>(it - categories.begin())) : std::nullopt;
  }

} // namespace

void LauncherCategories::reset() {
  const Layout layout = m_layout;
  *this = {};
  m_layout = layout;
}

bool LauncherCategories::update(
    const std::vector<LauncherCategory>& categories, bool hasRecentlyUsed, bool hasPinned, View defaultView
) {
  // Only the browser layouts show pins.
  const bool browsing = m_layout != Layout::Strip;
  hasPinned = browsing && hasPinned;
  if (!(browsing && m_slots.empty())
      && std::ranges::equal(categories, m_categories, {}, &LauncherCategory::label, &LauncherCategory::label)
      && hasRecentlyUsed == m_hasRecentlyUsed
      && hasPinned == m_hasPinned) {
    return false;
  }
  m_categories = categories;
  m_hasRecentlyUsed = hasRecentlyUsed;
  m_hasPinned = hasPinned;
  rebuildSlots(defaultView);
  if (!m_slots.empty()) {
    restoreSlot();
  }
  return true;
}

void LauncherCategories::rebuildSlots(View defaultView) {
  m_slots.clear();
  if (m_layout == Layout::Strip && m_categories.empty() && !m_hasRecentlyUsed) {
    return;
  }

  if (m_layout == Layout::Tabs) {
    if (m_hasRecentlyUsed) {
      m_slots.push_back({View::RecentlyUsed});
    }
    if (m_hasPinned) {
      m_slots.push_back({View::Pinned});
    }
    m_slots.push_back({View::All});
    if (!m_categories.empty()) {
      m_slots.push_back({View::Category});
    }
    const auto first = std::ranges::find(m_slots, defaultView, &Slot::view);
    if (first != m_slots.end()) {
      std::ranges::rotate(m_slots.begin(), first, first + 1);
    }
    return;
  }

  if (m_hasPinned) {
    m_slots.push_back({View::Pinned});
  }
  m_slots.push_back({View::All});
  if (m_hasRecentlyUsed) {
    m_slots.push_back({View::RecentlyUsed});
  }
  for (std::size_t i = 0; i < m_categories.size(); ++i) {
    m_slots.push_back({View::Category, i});
  }
}

void LauncherCategories::restoreSlot() {
  auto slot = slotOf(m_selection.view);
  if (m_selection.view == View::Category) {
    const auto category = activeCategory();
    if (!category.has_value()) {
      slot.reset();
    } else if (m_layout != Layout::Tabs) {
      *slot += *category;
    }
  }
  if (!slot.has_value()) {
    m_selection = {.view = View::All, .slot = slotOf(View::All).value_or(0), .category = {}};
    return;
  }
  m_selection.slot = *slot;
}

bool LauncherCategories::updateProvider(std::vector<LauncherCategory> categories, bool providerChanged) {
  if (providerChanged || !indexOf(categories, m_providerCategory).has_value()) {
    m_providerCategory.clear();
  }
  if (!providerChanged
      && std::ranges::equal(categories, m_providerCategories, [](const LauncherCategory& a, const LauncherCategory& b) {
           return a.label == b.label && a.glyphName == b.glyphName;
         })) {
    return false;
  }
  m_providerCategories = std::move(categories);
  return true;
}

std::optional<std::size_t> LauncherCategories::slotOf(View view) const {
  const auto it = std::ranges::find(m_slots, view, &Slot::view);
  return it != m_slots.end() ? std::optional(static_cast<std::size_t>(it - m_slots.begin())) : std::nullopt;
}

std::optional<std::size_t> LauncherCategories::activeCategory() const {
  return indexOf(m_categories, m_selection.category);
}

void LauncherCategories::selectAll() {
  m_selection.view = View::All;
  m_selection.slot = slotOf(View::All).value_or(0);
}

void LauncherCategories::selectDefault(View view) {
  auto slot = slotOf(view);
  if (!slot.has_value()) {
    view = View::All;
    slot = slotOf(view);
  }
  if (!slot.has_value()) {
    return;
  }
  m_selection = {.view = view, .slot = *slot, .category = {}};
  if (view == View::Category && !m_categories.empty()) {
    m_selection.category = m_categories.front().label;
  }
}

void LauncherCategories::selectSlot(std::size_t index) {
  const Slot& slot = m_slots[index];
  m_selection.slot = index;
  m_selection.view = slot.view;
  if (m_layout != Layout::Tabs) {
    m_selection.category = slot.view == View::Category ? m_categories[slot.categoryIndex].label : "";
  } else if (slot.view == View::Category && !activeCategory().has_value()) {
    // The tab returns to the category that was last open.
    m_selection.category = m_categories.front().label;
  }
}

void LauncherCategories::selectCategory(std::size_t index) {
  m_selection.view = View::Category;
  m_selection.category = m_categories[index].label;
  m_selection.slot = slotOf(View::Category).value_or(m_selection.slot);
}

std::size_t LauncherCategories::activeProviderOption() const {
  const auto index = indexOf(m_providerCategories, m_providerCategory);
  return index.has_value() ? *index + 1 : 0;
}

void LauncherCategories::selectProviderOption(std::size_t index) {
  m_providerCategory = index == 0 ? "" : m_providerCategories[index - 1].label;
}

std::vector<LauncherResult> LauncherCategories::filter(const std::vector<LauncherResult>& all, const Filter& by) const {
  std::vector<LauncherResult> results;
  if (m_layout != Layout::Strip && by.singleProvider) {
    std::ranges::copy_if(all, std::back_inserter(results), [this](const LauncherResult& result) {
      return m_providerCategory.empty() || result.category == m_providerCategory;
    });
    return results;
  }

  // Search across all apps while retaining the sidebar selection for when the query clears.
  switch (m_layout == Layout::Sidebar && by.searching ? View::All : m_selection.view) {
  case View::All:
    results = all;
    if (!by.scoped && !by.searching) {
      launcher_pins::sort(results, by.pinned, by.sortPinsByUsage);
    }
    break;
  case View::Pinned:
    std::ranges::copy_if(all, std::back_inserter(results), &LauncherResult::pinned);
    launcher_pins::sort(results, by.pinned, by.sortPinsByUsage);
    break;
  case View::RecentlyUsed:
    std::ranges::copy_if(all, std::back_inserter(results), [](const LauncherResult& result) {
      return result.recentlyUsedIndex > 0;
    });
    std::ranges::sort(results, [](const LauncherResult& a, const LauncherResult& b) {
      return a.recentlyUsedIndex > b.recentlyUsedIndex
          || (a.recentlyUsedIndex == b.recentlyUsedIndex
              && std::tie(a.providerId, a.id) < std::tie(b.providerId, b.id));
    });
    break;
  case View::Category:
    std::ranges::copy_if(all, std::back_inserter(results), [this](const LauncherResult& result) {
      return result.category == m_selection.category;
    });
    break;
  }
  return results;
}
