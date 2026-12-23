#pragma once

#include "ui/controls/roving_list_nav.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class Renderer;
class ScrollView;
struct LauncherCategory;

// A strip of launcher destinations or categories: a row of tabs, or a column inside a sidebar's scroll view.
class LauncherNavigation final : public RovingListNavHost {
public:
  LauncherNavigation(float scale, std::string key, ScrollView* sidebar = nullptr);

  void reset(bool iconsOnly, bool distribute = false);
  void addOption(const LauncherCategory& item, const std::function<void()>& activate, bool divider = false);
  void select(std::optional<std::size_t> index);
  // Adapts the buttons to the space the last layout gave them. Returns true when another layout is needed.
  bool fit(Renderer& renderer);

private:
  struct Entry {
    Button* button;
    std::string label;
  };
  ScrollView* m_sidebar;
  float m_scale;
  bool m_iconsOnly = false;
  bool m_distribute = false;
  bool m_showLabels = false;
  float m_fittedWidth = 0.0F;
  Flex* m_items = nullptr;
  std::vector<Entry> m_buttons;
};
