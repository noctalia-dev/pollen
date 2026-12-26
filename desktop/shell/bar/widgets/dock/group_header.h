#pragma once

#include "shell/bar/widgets/dock/geometry.h"

class Box;
struct ColorSpec;
class Label;
class Renderer;
class Widget;

namespace shell::dock {
  struct Group;

  class GroupHeader {
  public:
    void build(Box& box, const Widget& widget, const DockWidgetOptions& options, const Metrics& size, bool vertical);
    void update(const Group& group, const DockWidgetOptions& options, ColorSpec foreground, ColorSpec workspaceColor);
    HeaderLayout layout(
        Renderer& renderer, const Widget& widget, const DockWidgetOptions& options, const Metrics& size, bool vertical,
        float gap
    ) const;

  private:
    Box* m_badge = nullptr;
    Label* m_label = nullptr;
    Label* m_count = nullptr;
  };
} // namespace shell::dock
