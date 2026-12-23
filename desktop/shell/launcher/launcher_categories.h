#pragma once

#include "launcher/launcher_provider.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The views the launcher can narrow its results to, and which one is active: everything, pins, recent items or one
// category while browsing applications, or a category of the single provider that answered.
class LauncherCategories {
public:
  enum class View : std::uint8_t { All, Pinned, RecentlyUsed, Category };

  enum class Layout : std::uint8_t {
    Strip,   // one row with every view and category
    Tabs,    // one tab per view, with a second row for the categories
    Sidebar, // every view and category in a column
  };

  struct Slot {
    View view;
    std::size_t categoryIndex = 0;
  };

  struct Selection {
    View view = View::All;
    std::size_t slot = 0;
    std::string category;
  };

  struct Filter {
    const std::vector<std::string>& pinned;
    bool searching = false;
    // A single provider was asked, so the application views do not apply.
    bool scoped = false;
    bool singleProvider = false;
    bool sortPinsByUsage = false;
  };

  void setLayout(Layout layout) { m_layout = layout; }
  void reset();

  // Take over what a query found. True when the options changed.
  bool update(const std::vector<LauncherCategory>& categories, bool hasRecentlyUsed, bool hasPinned, View defaultView);
  bool updateProvider(std::vector<LauncherCategory> categories, bool providerChanged);

  [[nodiscard]] const std::vector<Slot>& slots() const noexcept { return m_slots; }
  [[nodiscard]] const std::vector<LauncherCategory>& categories() const noexcept { return m_categories; }
  [[nodiscard]] const Selection& selection() const noexcept { return m_selection; }
  [[nodiscard]] std::optional<std::size_t> slotOf(View view) const;
  // Position of the active category. Unset when none is active.
  [[nodiscard]] std::optional<std::size_t> activeCategory() const;

  void restore(Selection selection) { m_selection = std::move(selection); }
  void selectAll();
  // Falls back to All.
  void selectDefault(View view);
  void selectSlot(std::size_t index);
  void selectCategory(std::size_t index);

  [[nodiscard]] const std::vector<LauncherCategory>& providerCategories() const noexcept {
    return m_providerCategories;
  }
  // Position among the provider's options, where 0 stands for all of them.
  [[nodiscard]] std::size_t activeProviderOption() const;
  void selectProviderOption(std::size_t index);

  [[nodiscard]] std::vector<LauncherResult> filter(const std::vector<LauncherResult>& results, const Filter& by) const;

private:
  void rebuildSlots(View defaultView);
  void restoreSlot();

  Layout m_layout = Layout::Strip;
  std::vector<LauncherCategory> m_categories;
  bool m_hasRecentlyUsed = false;
  bool m_hasPinned = false;
  std::vector<Slot> m_slots;
  Selection m_selection;
  std::vector<LauncherCategory> m_providerCategories;
  std::string m_providerCategory;
};
