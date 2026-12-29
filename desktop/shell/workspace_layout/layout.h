#pragma once

#include "i18n/i18n.h"
#include "umbriel/workspace.h"

#include <utility>

namespace workspace_layout {
  constexpr std::string_view glyph(umbriel::Layout layout) {
    switch (layout) {
    case umbriel::Layout::Scrolling:
      return "columns-3";
    case umbriel::Layout::Dwindle:
      return "binary-tree";
    case umbriel::Layout::Master:
      return "layout-sidebar";
    case umbriel::Layout::Stacking:
      return "app-window";
    }
    std::unreachable();
  }

  inline std::string label(umbriel::Layout layout) {
    return i18n::tr("workspace-layout." + std::string(umbriel::layoutName(layout)));
  }
} // namespace workspace_layout
