#pragma once

#include "pollen-desktop-ipc/enum_option.h"

namespace pollen::desktop::ipc::dock {
  // Read-only config reply: bar name -> monitor match (empty for the base bar) -> widget names.
  inline constexpr char kMagnifiedDocks[] = "magnified_docks";
  inline constexpr char kPinned[] = "pinned";
  inline constexpr char kShowRunning[] = "show_running";
  inline constexpr char kCombineByApp[] = "combine_by_app";
  inline constexpr char kShowInstanceCount[] = "show_instance_count";
  inline constexpr char kShowWindowTitle[] = "show_window_title";
  inline constexpr char kLiveWindowPreviews[] = "live_window_previews";
  inline constexpr char kPreviewSize[] = "preview_size";
  inline constexpr char kShowAllOutputs[] = "show_all_outputs";
  inline constexpr char kOnlyActiveWorkspace[] = "only_active_workspace";
  inline constexpr char kHiddenWorkspaces[] = "hidden_workspaces";
  inline constexpr char kGroupByWorkspace[] = "group_by_workspace";
  inline constexpr char kHideEmptyWorkspaces[] = "hide_empty_workspaces";
  inline constexpr char kWorkspaceGroupContent[] = "workspace_group_content";
  inline constexpr char kWorkspaceGroupCapsule[] = "workspace_group_capsule";
  inline constexpr char kWorkspaceLabel[] = "workspace_label";
  inline constexpr char kWorkspaceLabelBadge[] = "workspace_label_badge";
  inline constexpr char kWorkspaceLabelPlacement[] = "workspace_label_placement";
  inline constexpr char kAppearance[] = "appearance";
  inline constexpr char kMagnificationScale[] = "magnification_scale";
  inline constexpr char kIconShadow[] = "icon_shadow";
  inline constexpr char kPreferSymbolicIcons[] = "prefer_symbolic_icons";
  inline constexpr char kColorizeIcons[] = "colorize_icons";

  enum class Appearance { Auto, Compact, Magnified };
  enum class PreviewSize { Small, Medium, Large };
  enum class WorkspaceLabel { None, Name, Number, Id };
  enum class WorkspaceLabelPlacement { Inside, Corner, Centered };
  enum class WorkspaceGroupContent { Icons, Count, Dots };

  inline constexpr EnumOption<PreviewSize> kPreviewSizes[] = {
      {PreviewSize::Small, "small", "settings.options.dock.preview-size.small"},
      {PreviewSize::Medium, "medium", "settings.options.dock.preview-size.medium"},
      {PreviewSize::Large, "large", "settings.options.dock.preview-size.large"},
  };
  inline constexpr EnumOption<Appearance> kAppearances[] = {
      {Appearance::Auto, "auto", "settings.options.dock.appearance.auto"},
      {Appearance::Compact, "compact", "settings.options.dock.appearance.compact"},
      {Appearance::Magnified, "magnified", "settings.options.dock.appearance.magnified"},
  };
  inline constexpr EnumOption<WorkspaceLabel> kWorkspaceLabels[] = {
      {WorkspaceLabel::None, "none", "settings.options.dock.workspace-label.none"},
      {WorkspaceLabel::Name, "name", "settings.options.dock.workspace-label.name"},
      {WorkspaceLabel::Number, "number", "settings.options.dock.workspace-label.number"},
      {WorkspaceLabel::Id, "id", "settings.options.dock.workspace-label.id"},
  };
  inline constexpr EnumOption<WorkspaceLabelPlacement> kWorkspaceLabelPlacements[] = {
      {WorkspaceLabelPlacement::Inside, "inside", "settings.options.dock.workspace-label-placement.inside"},
      {WorkspaceLabelPlacement::Corner, "corner", "settings.options.dock.workspace-label-placement.corner"},
      {WorkspaceLabelPlacement::Centered, "centered", "settings.options.dock.workspace-label-placement.centered"},
  };
  inline constexpr EnumOption<WorkspaceGroupContent> kWorkspaceGroupContents[] = {
      {WorkspaceGroupContent::Icons, "icons", "settings.options.dock.workspace-group-content.icons"},
      {WorkspaceGroupContent::Count, "count", "settings.options.dock.workspace-group-content.count"},
      {WorkspaceGroupContent::Dots, "dots", "settings.options.dock.workspace-group-content.dots"},
  };
} // namespace pollen::desktop::ipc::dock
