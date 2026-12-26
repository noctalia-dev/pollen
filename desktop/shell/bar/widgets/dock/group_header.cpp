#include "shell/bar/widgets/dock/group_header.h"

#include "shell/bar/widget.h"
#include "shell/bar/widgets/dock/model.h"
#include "shell/bar/widgets/workspaces/colors.h"
#include "ui/builders.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace shell::dock {
  using namespace pollen::desktop::ipc::dock;

  void GroupHeader::build(
      Box& box, const Widget& widget, const DockWidgetOptions& options, const Metrics& size, bool vertical
  ) {
    const bool showLabel = options.workspaceLabel != WorkspaceLabel::None;
    const bool count = options.workspaceGroupContent == WorkspaceGroupContent::Count;
    if (!showLabel && !count) {
      return;
    }
    const auto font = widget.labelFont().sized(
        std::min(
            {Style::fontSizeMini * widget.fontScale(), Style::fontSizeCaption * widget.fontScaleMultiplier(),
             size.cross * .55F}
        )
    );
    const bool combined = count
        && showLabel
        && !options.workspaceLabelBadge
        && options.workspaceLabelPlacement == WorkspaceLabelPlacement::Inside;
    const auto addText = [&](Box& parent, Label*& out, bool badge) {
      const float width = vertical ? size.cross - 2 : size.pitch * 2;
      parent.addChild(
          ui::label({
              .out = &out,
              .font = font,
              .maxWidth = std::max(1.F, width - (badge ? 4 * widget.contentScale() : 0.F)),
              .maxLines = 1,
              .ellipsize = combined ? TextEllipsize::Middle : TextEllipsize::End,
              .baselineMode = badge ? LabelBaselineMode::InkCentered : LabelBaselineMode::Text,
          })
      );
    };
    if (showLabel) {
      if (options.workspaceLabelBadge) {
        box.addChild(ui::box({.out = &m_badge}));
      }
      addText(m_badge ? *m_badge : box, m_label, m_badge != nullptr);
    }
    if (count && !combined) {
      addText(box, m_count, false);
    }
  }

  void GroupHeader::update(
      const Group& group, const DockWidgetOptions& options, ColorSpec foreground, ColorSpec workspaceColor
  ) {
    if (!options.workspaceGroupCapsule && (group.workspace.active || group.workspace.urgent)) {
      foreground = workspaceColor;
    }
    if (m_count) {
      m_count->setText(std::to_string(group.count));
      m_count->setColor(foreground);
    }
    if (!m_label) {
      return;
    }
    if (!m_count && options.workspaceGroupContent == WorkspaceGroupContent::Count) {
      m_label->setText(std::format("{}: {}", group.label, group.count));
    } else {
      m_label->setText(group.label);
    }
    if (m_badge) {
      m_badge->setFill(workspaceColor);
      m_label->setColor(workspaces::readableColorForFill(workspaceColor));
    } else {
      m_label->setColor(foreground);
    }
  }

  HeaderLayout GroupHeader::layout(
      Renderer& renderer, const Widget& widget, const DockWidgetOptions& options, const Metrics& size, bool vertical,
      float gap
  ) const {
    const auto place = [&](Node& node, WorkspaceLabelPlacement placement, float start) {
      const auto frame = headerLayout(
          placement, &node == m_badge, vertical ? node.height() : node.width(), vertical ? node.width() : node.height(),
          size.cross, gap
      );
      const float main = start + frame.main - frame.overhang;
      node.setPosition(vertical ? frame.cross : main, vertical ? main : frame.cross);
      return frame;
    };
    HeaderLayout header{};
    if (m_label) {
      m_label->measure(renderer);
      if (m_badge) {
        const float padding = 4 * widget.contentScale();
        // The label's line box includes leading. Keep the tag smaller than its workspace.
        const float height = std::round(std::min(size.cross * .7F, m_label->font().size + padding));
        float width = std::max(height, m_label->width() + padding);
        if (vertical) {
          width = std::min(width, size.cross);
        }
        m_badge->setFrameSize(width, height);
        m_badge->setRadius(widget.resolvedBarBackgroundRadius(width, height));
        m_label->setPosition(
            std::floor((width - m_label->width()) * .5F), std::floor((height - m_label->height()) * .5F)
        );
        header = place(*m_badge, options.workspaceLabelPlacement, 0);
      } else {
        header = place(*m_label, options.workspaceLabelPlacement, 0);
      }
    }
    if (m_count) {
      m_count->measure(renderer);
      header.length += place(*m_count, WorkspaceLabelPlacement::Inside, header.length - header.overhang).length;
    }
    return header;
  }
} // namespace shell::dock
