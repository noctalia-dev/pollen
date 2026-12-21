#pragma once

#include "pollen-desktop-ipc/enum_option.h"

#include <cstdint>

namespace pollen::desktop::ipc {
  enum class LauncherLayout : std::uint8_t {
    Full = 0,
    Simple = 1,
    StartMenu = 2,
  };

  inline constexpr EnumOption<LauncherLayout> kLauncherLayouts[] = {
      {LauncherLayout::Full, "full", "settings.options.shell.launcher-layout.full"},
      {LauncherLayout::Simple, "simple", "settings.options.shell.launcher-layout.simple"},
      {LauncherLayout::StartMenu, "startmenu", "settings.options.shell.launcher-layout.startmenu"},
  };

  enum class LauncherDefaultView : std::uint8_t {
    Recent = 0,
    Pinned = 1,
    All = 2,
    Categories = 3,
  };

  inline constexpr EnumOption<LauncherDefaultView> kLauncherDefaultViews[] = {
      {LauncherDefaultView::Recent, "recent", "settings.options.shell.launcher-default-view.recent"},
      {LauncherDefaultView::Pinned, "pinned", "settings.options.shell.launcher-default-view.pinned"},
      {LauncherDefaultView::All, "all", "settings.options.shell.launcher-default-view.all"},
      {LauncherDefaultView::Categories, "categories", "settings.options.shell.launcher-default-view.categories"},
  };
} // namespace pollen::desktop::ipc
