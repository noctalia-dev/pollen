#pragma once

#include "shell/panel/panel.h"
#include "umbriel/workspace.h"

#include <array>
#include <vector>

class Button;
class ConfigService;
class Flex;
class Label;
class ScrollView;
class WaylandConnection;
namespace umbriel {
  class DesktopState;
}

class WorkspaceLayoutPanel final : public Panel {
public:
  WorkspaceLayoutPanel(
      const umbriel::DesktopState& platform, const WaylandConnection& wayland, const ConfigService& config
  )
      : m_platform(platform), m_wayland(wayland), m_config(config) {}
  void create() override;
  float preferredWidth() const override;
  float preferredHeight() const override;
  PanelPlacement panelPlacement() const noexcept override;
  bool fitsContentHeight() const noexcept override { return true; }
  float measureContentHeight(Renderer& renderer, float contentWidth) override;
  void scrollFocusedInputIntoView(InputArea* area) override;

private:
  void doLayout(Renderer& renderer, float width, float height) override;
  void doUpdate(Renderer& renderer) override;
  void addLayouts(Flex& content);
  void addWindowControls(Flex& content);
  void sync();
  void syncWorkspaces(bool canMove, bool canMoveColumn);
  void report(bool ok);

  const umbriel::DesktopState& m_platform;
  const WaylandConnection& m_wayland;
  const ConfigService& m_config;
  Flex* m_rootLayout = nullptr;
  ScrollView* m_controls = nullptr;
  ScrollView* m_workspaces = nullptr;
  Label* m_target = nullptr;
  Label* m_count = nullptr;
  Label* m_error = nullptr;
  std::array<Button*, umbriel::layouts.size()> m_layoutButtons{};
  Flex* m_master = nullptr;
  Button* m_centerColumn = nullptr;
  Label* m_title = nullptr;
  Label* m_details = nullptr;
  Flex* m_windowControls = nullptr;
  Flex* m_extent = nullptr;
  Button* m_float = nullptr;
  Button* m_pin = nullptr;
  Button* m_fullscreen = nullptr;
  Button* m_maximize = nullptr;
  Button* m_minimize = nullptr;
  Button* m_center = nullptr;

  struct Row {
    wl_output* output = nullptr;
    Workspace workspace;
    Button* activate = nullptr;
    Button* move = nullptr;
    Button* moveColumn = nullptr;
  };
  std::vector<Row> m_rows;
};
