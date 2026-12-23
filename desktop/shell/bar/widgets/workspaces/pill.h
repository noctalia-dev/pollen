#pragma once

#include "icons/icon_resolver.h"
#include "render/core/renderer.h"
#include "shell/bar/widgets/workspaces/geometry.h"
#include "shell/bar/widgets/workspaces/model.h"

#include <optional>
#include <string>

class Box;
class Image;
class InputArea;
class Label;
class Node;

namespace shell::workspaces {
  class FocusedApp;

  // What drawing a pill's content takes, shared by all pills of a widget.
  struct PillContext {
    Renderer& renderer;
    const WorkspacesWidgetOptions& options;
    Metrics metrics;
    // Active and inactive labels share the configured weight: a heavier weight selects a different
    // face whose digits sit at a different height.
    TextFont font;
    bool vertical;
    bool hasFocusedApp;
    FocusedApp& focusedApp;
  };

  // Sizes all pills agree on. Thickness and cross size run across the bar.
  struct PillFrame {
    bool vertical = false;
    float thickness = 0.0F;
    float crossSize = 0.0F;
  };

  // One workspace in the row: its nodes in the container and what they show.
  class Pill {
  public:
    Pill(Node& container, const PillContext& context, const Entry& entry);

    const std::string& key() const noexcept { return m_key; }
    const Workspace& workspace() const noexcept { return m_workspace; }
    wl_output* output() const noexcept { return m_output; }
    InputArea* area() const noexcept { return m_area; }
    bool exiting() const noexcept { return m_exiting; }
    // Zero without a visible label.
    float labelHeight() const noexcept { return m_labelSize.height; }
    Extent separatorSize() const;
    // Length along the bar once settled, or nothing when the pill hides.
    std::optional<float> targetLength(const WorkspacesWidgetOptions& options) const;
    Snapshot snapshot(const Slot& slot) const;

    void update(const PillContext& context, const State& state, std::size_t displayIndex);
    // `reload` loads the focused app icon even when it did not change.
    void drawIcon(const PillContext& context, bool reload);
    void setColors(const WorkspacesWidgetOptions& options, bool focused, bool hovered);
    void layout(const PillFrame& frame, const Metrics& metrics, const Slot& slot, float gap, float radius);
    void remove(Node& container);

  private:
    void drawContent(const PillContext& context);
    void syncTooltip();
    void layoutContent(const PillFrame& frame, const Metrics& metrics, float length);

    Label* m_separator = nullptr;
    InputArea* m_area = nullptr;
    Box* m_indicator = nullptr;
    Label* m_text = nullptr;
    Image* m_icon = nullptr;
    Workspace m_workspace;
    wl_output* m_output;
    std::string m_key;
    std::string m_label;
    std::string m_tooltip;
    ResolvedAppIcon m_shownIcon;
    bool m_showLabel;
    bool m_exiting;
    Extent m_labelSize;
    Lengths m_lengths;
  };
} // namespace shell::workspaces
