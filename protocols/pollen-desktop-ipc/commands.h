#pragma once

#include <string_view>

namespace pollen::desktop::ipc::cmd {
  inline constexpr std::string_view recordingPause = "recording-pause";
  inline constexpr std::string_view recordingPauseToggle = "recording-pause-toggle";
  inline constexpr std::string_view recordingResume = "recording-resume";
  inline constexpr std::string_view recordingStart = "recording-start";
  inline constexpr std::string_view recordingStop = "recording-stop";
  inline constexpr std::string_view recordingToggle = "recording-toggle";
  inline constexpr std::string_view replaySave = "replay-save";
  inline constexpr std::string_view replayStart = "replay-start";
  inline constexpr std::string_view replayStop = "replay-stop";
  inline constexpr std::string_view replayToggle = "replay-toggle";
  inline constexpr std::string_view recordingInputs = "recording-inputs";
  inline constexpr std::string_view audioStatus = "audio-status";
  inline constexpr std::string_view audioAction = "audio-action";
  inline constexpr std::string_view effectsProfileSet = "effects-profile-set";
  inline constexpr std::string_view bluetoothStatus = "bluetooth-status";
  inline constexpr std::string_view bluetoothAction = "bluetooth-action";
  inline constexpr std::string_view calendarAccounts = "calendar-accounts";
  inline constexpr std::string_view calendarSave = "calendar-save";
  inline constexpr std::string_view calendarRemove = "calendar-remove";
  inline constexpr std::string_view calendarRefresh = "calendar-refresh";
  inline constexpr std::string_view communityPalettes = "community-palettes";
  inline constexpr std::string_view communityTemplates = "community-templates";
  inline constexpr std::string_view communityTemplate = "community-template";
  inline constexpr std::string_view configDump = "config-dump";
  inline constexpr std::string_view configOverrides = "config-overrides";
  inline constexpr std::string_view configReload = "config-reload";
  inline constexpr std::string_view defaultTerminal = "default-terminal";
  inline constexpr std::string_view desktopWidgetsEditOpen = "desktop-widgets-edit-open";
  inline constexpr std::string_view gtkThemes = "gtk-themes";
  inline constexpr std::string_view qtColorSchemes = "qt-color-schemes";
  inline constexpr std::string_view syncPointer = "sync-pointer";
  inline constexpr std::string_view iconTheme = "icon-theme";
  inline constexpr std::string_view identifyDisplays = "identify-displays";
  inline constexpr std::string_view networkStatus = "network-status";
  inline constexpr std::string_view networkSave = "network-save";
  inline constexpr std::string_view wifiEnable = "wifi-enable";
  inline constexpr std::string_view wifiDisable = "wifi-disable";
  inline constexpr std::string_view panelOpen = "panel-open";
  inline constexpr std::string_view wallpaperPanel = "wallpaper";
  inline constexpr std::string_view wallpaperSet = "wallpaper-set";
  inline constexpr std::string_view dismissWelcome = "dismiss-welcome";
  inline constexpr std::string_view palettes = "palettes";
  inline constexpr std::string_view templates = "templates";
  inline constexpr std::string_view themePalette = "theme-palette";
  inline constexpr std::string_view lockAppearance = "lock-appearance";
} // namespace pollen::desktop::ipc::cmd
