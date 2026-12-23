#include "shell/bar/widgets/workspaces/colors.h"

#include "umbriel/workspace.h"

namespace {
  ColorRole onRoleForFill(ColorRole fill) {
    switch (fill) {
    case ColorRole::Primary:
      return ColorRole::OnPrimary;
    case ColorRole::Secondary:
      return ColorRole::OnSecondary;
    case ColorRole::Tertiary:
      return ColorRole::OnTertiary;
    case ColorRole::Error:
      return ColorRole::OnError;
    case ColorRole::PrimaryContainer:
      return ColorRole::OnPrimaryContainer;
    case ColorRole::SecondaryContainer:
      return ColorRole::OnSecondaryContainer;
    case ColorRole::TertiaryContainer:
      return ColorRole::OnTertiaryContainer;
    case ColorRole::ErrorContainer:
      return ColorRole::OnErrorContainer;
    case ColorRole::Surface:
    case ColorRole::SurfaceContainerLow:
    case ColorRole::SurfaceContainer:
    case ColorRole::SurfaceContainerHigh:
    case ColorRole::SurfaceContainerHighest:
    case ColorRole::OutlineVariant:
    case ColorRole::Shadow:
    case ColorRole::Scrim:
    case ColorRole::OnPrimary:
    case ColorRole::OnPrimaryContainer:
    case ColorRole::OnSecondary:
    case ColorRole::OnSecondaryContainer:
    case ColorRole::OnTertiary:
    case ColorRole::OnTertiaryContainer:
    case ColorRole::OnError:
    case ColorRole::OnErrorContainer:
    case ColorRole::OnSurface:
    case ColorRole::OnSurfaceVariant:
      return ColorRole::OnSurface;
    }
    return ColorRole::OnSurface;
  }
} // namespace

namespace shell::workspaces {
  ColorSpec fillColor(const Workspace& workspace, bool focused, const WorkspacesWidgetOptions& options) {
    if (workspace.active) {
      return focused ? options.focusedColor : options.occupiedColor;
    }
    if (workspace.urgent) {
      return options.urgentColor;
    }
    if (workspace.occupied) {
      return options.occupiedColor;
    }
    ColorSpec color = options.emptyColor;
    color.alpha *= 0.55F;
    return color;
  }

  ColorSpec textColor(const Workspace& workspace, bool focused, const WorkspacesWidgetOptions& options) {
    const ColorSpec color = workspace.urgent ? options.urgentColor : fillColor(workspace, focused, options);
    return options.style == WorkspacesStyle::Minimal ? color : readableColorForFill(color);
  }

  ColorSpec readableColorForFill(const ColorSpec& fill) {
    if (fill.role.has_value()) {
      return colorSpecFromRole(onRoleForFill(*fill.role));
    }
    return fixedColorSpec(readableTextColorForBackground(resolveColorSpec(fill)));
  }
} // namespace shell::workspaces
