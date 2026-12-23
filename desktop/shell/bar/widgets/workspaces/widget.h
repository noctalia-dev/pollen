#pragma once

#include "icons/app_icon_state.h"
#include "icons/icon_resolver.h"
#include "render/animation/animation_manager.h"
#include "shell/bar/widget.h"
#include "shell/bar/widgets/workspaces/model.h"
#include "ui/palette.h"
#include "ui/signal.h"
#include "umbriel/compositor_platform.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class Box;
class ConfigService;
class Image;
class InputArea;
class Label;

class WorkspacesWidget : public Widget {
public:
  WorkspacesWidget(
      CompositorPlatform& platform, ConfigService& config, wl_output* output, WorkspacesWidgetOptions options
  );
  ~WorkspacesWidget() override;

  void create() override;
  bool wantsBarHoverHighlight() const noexcept override { return false; }

private:
  struct Item;

  void doLayout(Renderer& renderer, float containerWidth, float containerHeight) override;
  void doUpdate(Renderer& renderer) override;
  void rebuild(Renderer& renderer);
  void computeTargets();
  void updateItemFlowPositions();
  void retarget(Renderer& renderer);
  void updateContainerSize();
  void startAnimation();
  void cancelAnimation();
  void finishAnimation();
  void applyItemLayout(Item& item);
  void applyItemLayouts();
  void snapshotItemsForRebuild();
  void scheduleRebuildFromSnapshot();
  float workspacePillRadius(float width, float height) const noexcept;
  float workspaceMainAxisMinWidth(float baseSize, bool active) const noexcept;

  std::optional<ActiveToplevel> activeWindow() const;
  bool hasFocusedApp() const;
  float focusedPillIconSize() const noexcept;
  float focusedPillDotSize() const noexcept;
  float focusedPillActiveMainAxisSize(
      float textWidth, float textHeight, bool showLabel, bool hasIcon, float baseSize, float padding
  ) const noexcept;
  void syncActiveWindowIcon(Renderer& renderer, Item& item);
  bool isMinimal() const noexcept { return m_options.style == WorkspacesStyle::Minimal; }
  bool isFocusHint() const noexcept { return m_options.style == WorkspacesStyle::FocusHint; }
  // FocusHint is the only style that draws the focused app icon.
  bool showsActiveIcon() const noexcept { return isFocusHint() && m_options.showIcons; }
  void syncWidgetVisibility(bool showWidget);
  void recalculateItemMetrics(Renderer& renderer, Item& item, const Workspace& workspace, std::size_t displayIndex);
  void ensureItemLabel(Renderer& renderer, Item& item, const Workspace& workspace);
  void syncItemTooltip(Item& item, const Workspace& workspace);
  void setWorkspaceClickHandler(InputArea& area, wl_output* output, const Workspace& workspace);
  void applyItemVisualStyle(Item& item);
  void updateHoverOverlay();

  struct Item {
    InputArea* area = nullptr;
    Box* indicator = nullptr;
    Label* text = nullptr;
    Image* icon = nullptr;
    Label* separator = nullptr;
    Workspace workspace;
    wl_output* output = nullptr;
    std::string key;
    std::string label;
    std::string tooltip;
    ResolvedAppIcon iconSource;
    bool showLabel = false;
    bool exiting = false;
    float inactiveWidth = 0.0F;
    float activeWidth = 0.0F;
    float fromWidth = 0.0F;
    float targetX = 0.0F;
    float targetWidth = 0.0F;
    float currentX = 0.0F;
    float currentWidth = 0.0F;
    float fromOpacity = 1.0F;
    float targetOpacity = 1.0F;
    float currentOpacity = 1.0F;
  };

  bool workspaceUsesFocusedStyle(const Workspace& workspace, wl_output* output) const;
  ColorSpec workspaceFillColor(const Workspace& workspace, wl_output* output) const;
  ColorSpec workspaceTextColor(const Workspace& workspace, wl_output* output) const;
  static ColorRole onRoleForFill(ColorRole fill);
  static ColorSpec readableColorForFill(const ColorSpec& fill);

  CompositorPlatform& m_platform;
  ConfigService& m_configService;
  wl_output* m_output = nullptr;
  const WorkspacesWidgetOptions m_options;
  wl_output* m_lastFocusedOutput = nullptr;
  std::string m_cachedActiveWindowAppId;
  IconResolver m_iconResolver;
  ToplevelIcon m_windowIcon;
  AppIconState m_iconState;
  Node* m_container = nullptr;
  std::vector<shell::workspaces::State> m_cachedState;
  std::vector<Item> m_items;
  std::vector<shell::workspaces::Snapshot> m_rebuildSnapshot;
  bool m_rebuildPending = true;
  bool m_iconColorizeRefreshPending = false;
  std::uint64_t m_textMetricsGeneration = 0;
  Signal<>::ScopedConnection m_appIconColorizeConn;

  float m_gap = 0.0F;
  float m_indicatorHeight = 0.0F;
  float m_crossSize = 0.0F;
  Box* m_hoverOverlay = nullptr;
  InputArea* m_hoveredArea = nullptr;
  bool m_isVertical = false;

  AnimationManager::Id m_animId = 0;
};
