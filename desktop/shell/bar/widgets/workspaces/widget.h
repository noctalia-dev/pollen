#pragma once

#include "render/animation/animation_manager.h"
#include "shell/bar/widget.h"
#include "shell/bar/widgets/workspaces/focused_app.h"
#include "shell/bar/widgets/workspaces/geometry.h"
#include "shell/bar/widgets/workspaces/model.h"
#include "shell/bar/widgets/workspaces/pill.h"
#include "ui/signal.h"
#include "umbriel/desktop_state.h"

#include <cstdint>
#include <vector>

class Box;
class ConfigService;
class InputArea;

class WaylandConnection;

class WorkspacesWidget : public Widget {
public:
  WorkspacesWidget(
      umbriel::DesktopState& platform, WaylandConnection& wayland, ConfigService& config, wl_output* output,
      WorkspacesWidgetOptions options
  );
  ~WorkspacesWidget() override;

  void create() override;
  bool wantsBarHoverHighlight() const noexcept override { return false; }

private:
  void doLayout(Renderer& renderer, float containerWidth, float containerHeight) override;
  void doUpdate(Renderer& renderer) override;
  std::vector<shell::workspaces::State> shownWorkspaces() const;
  bool isMinimal() const noexcept { return m_options.style == WorkspacesStyle::Minimal; }
  shell::workspaces::Metrics metrics() const { return {m_options, m_contentScale}; }
  shell::workspaces::PillContext pillContext(Renderer& renderer);

  void clearPills();
  void rebuild(Renderer& renderer);
  void retarget(Renderer& renderer);
  void snapshotPills();
  void scheduleRebuildFromSnapshot();
  void setClickHandler(const shell::workspaces::Pill& pill);
  void setHoverHandlers(InputArea& area);
  void setHovered(InputArea* area);
  void colorPills();

  void retargetFlow();
  void layoutPills();
  void layoutHoverOverlay();
  void updateContainerSize();
  void startAnimation();
  void cancelAnimation();
  void finishAnimation();

  umbriel::DesktopState& m_platform;
  WaylandConnection& m_wayland;
  wl_output* m_output = nullptr;
  const WorkspacesWidgetOptions m_options;
  wl_output* m_lastFocusedOutput = nullptr;
  shell::workspaces::FocusedApp m_focusedApp;
  Node* m_container = nullptr;
  std::vector<shell::workspaces::State> m_cachedState;
  std::vector<shell::workspaces::Pill> m_pills;
  // One slot per pill, in the same order.
  shell::workspaces::Flow m_flow;
  shell::workspaces::PillFrame m_frame;
  std::vector<shell::workspaces::Snapshot> m_rebuildSnapshot;
  bool m_rebuildPending = true;
  bool m_iconColorizeRefreshPending = false;
  std::uint64_t m_textMetricsGeneration = 0;
  Signal<>::ScopedConnection m_appIconColorizeConn;
  Signal<>::ScopedConnection m_roundingConn;

  Box* m_hoverOverlay = nullptr;
  InputArea* m_hoveredArea = nullptr;
  AnimationManager::Id m_animId = 0;
};
