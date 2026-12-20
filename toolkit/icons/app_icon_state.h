#pragma once

#include "icons/desktop_entry.h"
#include "icons/icon_resolver.h"

#include <cstdint>

// A widget can reuse its current icons until the source preference,
// installed applications or theme changes.
class AppIconState {
public:
  bool update(AppIconSource source) {
    const auto entries = desktopEntriesVersion();
    const auto theme = IconResolver::themeGeneration();
    const bool changed = source != m_source || entries != m_entries || theme != m_theme;
    m_source = source;
    m_entries = entries;
    m_theme = theme;
    return changed;
  }

private:
  AppIconSource m_source = AppIconSource::DESKTOP;
  std::uint64_t m_entries = 0;
  std::uint64_t m_theme = 0;
};
