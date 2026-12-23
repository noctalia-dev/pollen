#pragma once

#include <string_view>

namespace pollen::desktop::ipc::cmd {
  inline constexpr std::string_view bluetoothDiscoverable = "bluetooth-discoverable";
  inline constexpr std::string_view calendarAccounts = "calendar-accounts";
  inline constexpr std::string_view calendarSave = "calendar-save";
  inline constexpr std::string_view calendarRemove = "calendar-remove";
  inline constexpr std::string_view calendarRefresh = "calendar-refresh";
  inline constexpr std::string_view configDump = "config-dump";
  inline constexpr std::string_view configOverrides = "config-overrides";
  inline constexpr std::string_view configReload = "config-reload";
  inline constexpr std::string_view defaultTerminal = "default-terminal";
  inline constexpr std::string_view iconTheme = "icon-theme";
  inline constexpr std::string_view panelOpen = "panel-open";
  inline constexpr std::string_view wallpaperPanel = "wallpaper";
  inline constexpr std::string_view palettes = "palettes";
  inline constexpr std::string_view templates = "templates";
  inline constexpr std::string_view themePalette = "theme-palette";
} // namespace pollen::desktop::ipc::cmd
