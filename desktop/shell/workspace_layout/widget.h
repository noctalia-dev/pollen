#pragma once

#include "shell/bar/widget.h"
#include "shell/bar/widget_definition.h"

class Glyph;
namespace umbriel {
  class DesktopState;
}

class WorkspaceLayoutWidget final : public Widget {
public:
  struct Options {
    bool showLayoutName = false;
    bool showWorkspaceName = false;
  };

  WorkspaceLayoutWidget(const umbriel::DesktopState& platform, Options options)
      : m_platform(platform), m_options(options) {}
  void create() override;

private:
  void doLayout(Renderer& renderer, float containerWidth, float containerHeight) override;
  void doUpdate(Renderer& renderer) override;

  const umbriel::DesktopState& m_platform;
  Options m_options;
  Glyph* m_glyph = nullptr;
  Label* m_label = nullptr;
  bool m_vertical = false;
};

const pollen::desktop::bar::WidgetDefinition<WorkspaceLayoutWidget::Options>& workspaceLayoutWidgetDefinition();
