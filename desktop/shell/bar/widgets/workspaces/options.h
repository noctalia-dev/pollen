#pragma once

#include "ui/palette.h"

#include <cstdint>
#include <string>
#include <vector>

enum class WorkspacesStyle : std::uint8_t {
  Regular,
  Minimal,
  FocusHint,
};

enum class WorkspacesLabelSource : std::uint8_t {
  Id,
  Name,
};

struct WorkspacesWidgetOptions {
  WorkspacesStyle style = WorkspacesStyle::Regular;
  WorkspacesLabelSource labelSource = WorkspacesLabelSource::Id;
  bool showLabels = true;
  bool showIcons = true;
  bool colorizeIcons = false;
  ColorSpec focusedColor = colorSpecFromRole(ColorRole::Primary);
  ColorSpec occupiedColor = colorSpecFromRole(ColorRole::Secondary);
  ColorSpec emptyColor = colorSpecFromRole(ColorRole::Secondary);
  ColorSpec urgentColor = colorSpecFromRole(ColorRole::Error);
  ColorSpec separatorColor = colorSpecFromRole(ColorRole::OnSurface);
  bool changeColorOnHover = true;
  std::size_t maxLabelChars = 1;
  bool labelsOnlyWhenOccupied = false;
  bool hideWhenEmpty = false;
  std::vector<std::string> monitors;
  std::string separator;
  float pillScale = 1.0F;
  float activePillSize = 2.2F;
  float inactivePillSize = 1.0F;
  bool focusedOutputOnly = false;

  // FocusHint is the only style that draws the focused app icon.
  bool showsFocusedApp() const noexcept { return style == WorkspacesStyle::FocusHint && showIcons; }
};
