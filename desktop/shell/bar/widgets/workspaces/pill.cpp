#include "shell/bar/widgets/workspaces/pill.h"

#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "shell/bar/widgets/workspaces/colors.h"
#include "shell/bar/widgets/workspaces/focused_app.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace shell::workspaces {
  Pill::Pill(Node& container, const PillContext& context, const Entry& entry)
      : m_workspace(entry.workspace), m_output(entry.output), m_key(entry.key), m_label(entry.label),
        m_showLabel(entry.showLabel), m_exiting(entry.exiting) {
    if (!context.options.separator.empty()) {
      m_separator = static_cast<Label*>(container.addChild(
          ui::label({
              .text = context.options.separator,
              .font = context.font,
              .color = context.options.separatorColor,
              .visible = false,
              .participatesInLayout = false,
          })
      ));
      m_separator->measure(context.renderer);
    }

    m_area = static_cast<InputArea*>(container.addChild(ui::inputArea({})));
    m_area->setClipChildren(true);
    // Minimal draws labels and nothing else; an unlabeled entry keeps its layout
    // slot as empty space.
    if (context.options.style != WorkspacesStyle::Minimal) {
      m_indicator = static_cast<Box*>(m_area->addChild(ui::box({})));
    }
    drawContent(context);
    if (!m_exiting) {
      syncTooltip();
    }
  }

  Extent Pill::separatorSize() const {
    return m_separator != nullptr ? Extent{m_separator->width(), m_separator->height()} : Extent{};
  }

  std::optional<float> Pill::targetLength(const WorkspacesWidgetOptions& options) const {
    if (m_exiting || isHidden(m_workspace, options)) {
      return std::nullopt;
    }
    return m_workspace.active ? m_lengths.active : m_lengths.inactive;
  }

  Snapshot Pill::snapshot(const Slot& slot) const {
    return {
        .key = m_key,
        .workspace = m_workspace,
        .output = m_output,
        .label = m_label,
        .showLabel = m_showLabel,
        .width = slot.widthState,
        .opacity = slot.opacityState,
    };
  }

  void Pill::update(const PillContext& context, const State& state, std::size_t displayIndex) {
    m_workspace = state.workspace;
    m_output = state.output;
    m_label = label(m_workspace, displayIndex, context.options);
    m_showLabel = showsLabel(m_workspace, m_label, context.hasFocusedApp, context.options);
    drawContent(context);
    syncTooltip();
  }

  void Pill::drawContent(const PillContext& context) {
    m_labelSize = {};
    if (!m_exiting && isHidden(m_workspace, context.options)) {
      m_lengths = {};
      return;
    }

    if (m_showLabel) {
      const TextMetrics text = context.renderer.measureText(m_label, context.font);
      m_labelSize = {
          .width = std::max(text.right - text.left, text.inkRight - text.inkLeft), .height = text.bottom - text.top
      };
      if (m_text == nullptr && !m_label.empty()) {
        m_text = static_cast<Label*>(
            m_area->addChild(ui::label({.font = context.font, .baselineMode = LabelBaselineMode::Text}))
        );
      }
      if (m_text != nullptr) {
        m_text->setText(m_label);
        m_text->measure(context.renderer);
      }
    }
    m_lengths = context.metrics.pillLengths(
        m_labelSize, m_showLabel, m_workspace.active, m_workspace.active && context.hasFocusedApp, context.vertical
    );

    if (context.options.showsFocusedApp() && m_workspace.active && m_icon == nullptr) {
      m_icon = static_cast<Image*>(m_area->addChild(
          ui::image({
              .fit = ImageFit::Contain,
              .styleRadius = Style::radiusSm,
              .width = context.metrics.iconSize,
              .height = context.metrics.iconSize,
          })
      ));
    }
    drawIcon(context, false);
  }

  void Pill::drawIcon(const PillContext& context, bool reload) {
    if (m_icon == nullptr) {
      return;
    }
    if (m_workspace.active) {
      context.focusedApp.draw(context.renderer, *m_icon, m_shownIcon, context.metrics.iconSize, reload);
      return;
    }
    if (!m_shownIcon.empty() || m_icon->hasImage()) {
      m_shownIcon = {};
      m_icon->clear(context.renderer);
    }
    m_icon->setVisible(false);
  }

  void Pill::syncTooltip() {
    // update() runs on every workspace change; only touch the tooltip when its text changes.
    std::string text = tooltip(m_workspace, m_label, m_showLabel);
    if (text == m_tooltip) {
      return;
    }
    m_tooltip = text;
    if (text.empty()) {
      m_area->clearTooltip();
    } else {
      m_area->setTooltip(std::move(text));
    }
  }

  void Pill::setColors(const WorkspacesWidgetOptions& options, bool focused, bool hovered) {
    if (m_indicator != nullptr) {
      auto fill = fillColor(m_workspace, focused, options);
      if (hovered) {
        const auto ink = readableColorForFill(fill).role.value_or(ColorRole::OnSurface);
        fill = interactionFill(fill, Interaction::Hover, ink);
      }
      m_indicator->setFill(fill);
      m_indicator->clearBorder();
    }
    if (m_text != nullptr && m_showLabel) {
      m_text->setColor(textColor(m_workspace, focused, options));
    }
  }

  void Pill::remove(Node& container) {
    container.removeChild(m_area);
    if (m_separator != nullptr) {
      container.removeChild(m_separator);
    }
  }

  void Pill::layout(const PillFrame& frame, const Metrics& metrics, const Slot& slot, float gap, float radius) {
    if (m_separator != nullptr) {
      m_separator->setVisible(slot.gapProgress > 0.0F);
      m_separator->setOpacity(slot.gapProgress);
      const float gapCenter = slot.x - gap * slot.gapProgress * 0.5F;
      if (frame.vertical) {
        m_separator->setPosition(
            (frame.crossSize - m_separator->width()) * 0.5F, gapCenter - m_separator->height() * 0.5F
        );
      } else {
        m_separator->setPosition(
            gapCenter - m_separator->width() * 0.5F, (frame.crossSize - m_separator->height()) * 0.5F
        );
      }
    }

    const bool visible = slot.targetOpacity > 0.0F || slot.width > 0.0F;
    m_area->setVisible(visible);
    m_area->setParticipatesInLayout(visible);
    m_area->setOpacity(std::clamp(slot.opacity, 0.0F, 1.0F));

    const float position = std::round(slot.x);
    const float width = frame.vertical ? frame.thickness : slot.width;
    const float height = frame.vertical ? slot.width : frame.thickness;
    const float crossPosition = (frame.crossSize - frame.thickness) * 0.5F;
    m_area->setPosition(frame.vertical ? crossPosition : position, frame.vertical ? position : crossPosition);
    m_area->setFrameSize(width, height);
    if (m_indicator != nullptr) {
      if (metrics.style == WorkspacesStyle::FocusHint && !m_workspace.active) {
        const float dotSize = metrics.dotSize;
        m_indicator->setPosition((width - dotSize) * 0.5F, (height - dotSize) * 0.5F);
        m_indicator->setFrameSize(dotSize, dotSize);
        m_indicator->setStyleRadius(dotSize * 0.5F);
      } else {
        m_indicator->setPosition(0.0F, 0.0F);
        m_indicator->setFrameSize(width, height);
        m_indicator->setRadius(radius);
      }
    }
    layoutContent(frame, metrics, slot.width);
  }

  void Pill::layoutContent(const PillFrame& frame, const Metrics& metrics, float length) {
    const bool showText = m_showLabel
        && m_text != nullptr
        && !m_label.empty()
        && length + 0.5F >= m_lengths.inactive
        && (metrics.style != WorkspacesStyle::FocusHint || m_workspace.active);
    const bool showIcon = m_icon != nullptr && m_workspace.active && m_icon->hasImage();
    if (m_text != nullptr) {
      m_text->setVisible(showText);
    }
    if (m_icon != nullptr) {
      m_icon->setVisible(showIcon);
    }
    if (!showText && !showIcon) {
      return;
    }

    const float iconSize = metrics.iconSize;
    const float iconGap = metrics.iconGap;

    if (frame.vertical) {
      const float textHeight = showText ? m_text->height() : 0.0F;
      const float contentWidth = std::max(showText ? m_text->width() : 0.0F, showIcon ? iconSize : 0.0F);
      const float contentHeight = textHeight + (showText && showIcon ? iconGap : 0.0F) + (showIcon ? iconSize : 0.0F);
      const float contentX = (frame.thickness - contentWidth) * 0.5F;
      float cursorY = (length - contentHeight) * 0.5F;

      if (showText) {
        const float textX = contentX + (contentWidth - m_text->width()) * 0.5F;
        m_text->setPosition(std::max(0.0F, textX), cursorY);
        cursorY += textHeight + iconGap;
      }
      if (showIcon) {
        m_icon->setSize(iconSize, iconSize);
        const float iconX = contentX + (contentWidth - iconSize) * 0.5F;
        m_icon->setPosition(std::max(0.0F, iconX), cursorY);
      }
      return;
    }

    const float textWidth = showText ? m_text->width() : 0.0F;
    const float iconWidth = showIcon ? iconSize : 0.0F;
    const float contentWidth = textWidth + (showText && showIcon ? iconGap : 0.0F) + iconWidth;
    const float contentHeight = std::max(showText ? m_text->height() : 0.0F, iconWidth);
    float cursorX = (length - contentWidth) * 0.5F;
    const float contentY = (frame.thickness - contentHeight) * 0.5F;

    if (showText) {
      const float textY = contentY + (contentHeight - m_text->height()) * 0.5F;
      m_text->setPosition(std::max(0.0F, cursorX), textY);
      cursorX += textWidth + iconGap;
    }
    if (showIcon) {
      m_icon->setSize(iconSize, iconSize);
      m_icon->setPosition(std::max(0.0F, cursorX), contentY + (contentHeight - iconSize) * 0.5F);
    }
  }
} // namespace shell::workspaces
