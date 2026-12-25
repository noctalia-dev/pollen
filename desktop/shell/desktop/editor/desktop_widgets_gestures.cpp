#include "render/scene/input_area.h"
#include "shell/desktop/desktop_widget_layout.h"
#include "shell/desktop/editor/desktop_widgets_editor.h"
#include "ui/controls/box.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace {
  constexpr float kLassoClickSlop = 4.0F;
  constexpr float kRotationSnap = std::numbers::pi_v<float> / 12.0F;

  float normalizeAngle(float radians) { return std::remainder(radians, 2.0F * std::numbers::pi_v<float>); }

  const WaylandOutput* outputAtGlobalPoint(const WaylandConnection& wayland, double x, double y) {
    for (const auto& output : wayland.outputs()) {
      if (!desktop_widgets::usableOutput(output)) {
        continue;
      }
      const double localX = x - output.logicalX;
      const double localY = y - output.logicalY;
      if (localX >= 0
          && localY >= 0
          && localX < output.effectiveLogicalWidth()
          && localY < output.effectiveLogicalHeight()) {
        return &output;
      }
    }
    return nullptr;
  }

  // The center guide wins before any edge alignment or grid quantization.
  struct SnapAxis {
    float center;
    float halfExtent;
    float origin;
    float threshold;
    float distance;
    float offset = 0.0F;

    SnapAxis(float value, float extent, float span, float tolerance)
        : center(value), halfExtent(extent * 0.5F), origin(span * 0.5F), threshold(tolerance), distance(tolerance) {
      guide(origin);
      guide(0.0F);
      guide(span);
    }

    void consider(float delta) {
      if (std::abs(delta) < distance) {
        distance = std::abs(delta);
        offset = delta;
      }
    }
    void guide(float line) {
      const float delta = line - center;
      consider(delta);
      consider(delta + halfExtent);
      consider(delta - halfExtent);
    }
    float snapped(float cell) {
      if (std::abs(center - origin) <= threshold) {
        return origin;
      }
      if (cell <= 0.0F) {
        return center;
      }
      if (distance == threshold) {
        distance = cell;
        for (float point : {center, center - halfExtent, center + halfExtent}) {
          consider(origin + std::round((point - origin) / cell) * cell - point);
        }
      }
      return center + offset;
    }
  };

  void clampPosition(float& x, float& y, const LayerSurface& surface, float width, float height) {
    x = std::clamp(x, 0.0F, std::max(0.0F, static_cast<float>(surface.width()) - width));
    y = std::clamp(y, 0.0F, std::max(0.0F, static_cast<float>(surface.height()) - height));
  }
} // namespace

void DesktopWidgetsEditor::clampToolbarPosition(OverlaySurface& surface, float width, float height) {
  clampPosition(surface.toolbarX, surface.toolbarY, *surface.surface, width, height);
}

void DesktopWidgetsEditor::clampInspectorPosition(OverlaySurface& surface, float width, float height) {
  clampPosition(surface.inspectorX, surface.inspectorY, *surface.surface, width, height);
}

void DesktopWidgetsEditor::startToolbarDrag(const std::string& outputName) {
  if (auto* overlay = findSurface(outputName)) {
    m_drag = {
        .mode = DragMode::ToolbarMove,
        .surfaceOutputName = outputName,
        .startSceneX = m_currentEventSceneX,
        .startSceneY = m_currentEventSceneY,
        .initialX = overlay->toolbarX,
        .initialY = overlay->toolbarY
    };
  }
}

void DesktopWidgetsEditor::startInspectorDrag(const std::string& outputName) {
  if (auto* overlay = findSurface(outputName)) {
    m_drag = {
        .mode = DragMode::InspectorMove,
        .surfaceOutputName = outputName,
        .startSceneX = m_currentEventSceneX,
        .startSceneY = m_currentEventSceneY,
        .initialX = overlay->inspectorX,
        .initialY = overlay->inspectorY
    };
  }
}

void DesktopWidgetsEditor::startLassoDrag(const std::string& outputName) {
  m_drag = {
      .mode = DragMode::Lasso,
      .surfaceOutputName = outputName,
      .startSceneX = m_currentEventSceneX,
      .startSceneY = m_currentEventSceneY,
      .lassoAdditive = m_ctrlHeld
  };
}

void DesktopWidgetsEditor::DragState::selectLasso(DesktopWidgetsEditor& editor, OverlaySurface& target) const {
  if (!lassoAdditive) {
    editor.clearSelection();
  }
  const auto x = editor.m_currentEventSceneX;
  const auto y = editor.m_currentEventSceneY;
  if (std::abs(x - startSceneX) < kLassoClickSlop && std::abs(y - startSceneY) < kLassoClickSlop) {
    return;
  }
  const auto [left, right] = std::minmax(startSceneX, x);
  const auto [top, bottom] = std::minmax(startSceneY, y);
  // Use stacking order, so the primary selection is the topmost intersecting widget.
  for (const auto& state : editor.m_snapshot.widgets()) {
    const auto it = target.views.find(state.id);
    if (it == target.views.end()) {
      continue;
    }
    const auto& view = it->second;
    const auto bounds = computeWidgetTransformBounds(
        view.cx, view.cy, view.intrinsicWidth, view.intrinsicHeight, 1.0F, state.rotationRad
    );
    if (bounds.left >= right
        || bounds.left + bounds.aabbWidth <= left
        || bounds.top >= bottom
        || bounds.top + bounds.aabbHeight <= top) {
      continue;
    }
    editor.m_selectedWidgetIds.insert(state.id);
    editor.m_selectedWidgetId = state.id;
  }
}

const DesktopWidgetState& DesktopWidgetsEditor::DragState::displayed(const DesktopWidgetState& state) const {
  const auto it = members.find(state.id);
  return it == members.end() ? state : it->second.preview;
}

void DesktopWidgetsEditor::startDrag(DragMode mode, const std::string& widgetId, std::size_t corner) {
  auto* source = findSurfaceForWidget(widgetId);
  if (!source) {
    return;
  }
  m_drag = {
      .mode = mode,
      .surfaceOutputName = source->outputName,
      .startSceneX = m_currentEventSceneX,
      .startSceneY = m_currentEventSceneY,
      .widgetId = widgetId,
      .corner = corner
  };
  for (const auto& state : m_snapshot.widgets()) {
    const auto it = source->views.find(state.id);
    if (!isWidgetSelected(state.id) || it == source->views.end()) {
      continue;
    }
    const auto& view = it->second;
    m_drag.members.emplace(
        state.id,
        DragState::Member{state, view.cx, view.cy, view.intrinsicWidth, view.intrinsicHeight, view.canvasScale}
    );
  }
  if (!m_drag.members.contains(widgetId)) {
    m_drag = {};
  }
}

void DesktopWidgetsEditor::DragState::transform(
    DesktopWidgetsEditor& editor, const WaylandOutput& output, OverlaySurface& target, float x, float y
) {
  auto& primary = members.at(widgetId);
  const auto* draft = editor.findWidgetState(widgetId);
  if (!draft) {
    return;
  }
  const bool crossing = target.outputName != surfaceOutputName;
  const bool snap = editor.shouldSnap();
  const float cell = static_cast<float>(std::max(1, editor.m_snapshot.grid.cellSize));
  const float dx = x - startSceneX;
  const float dy = y - startSceneY;
  float pivotX = primary.cx;
  float pivotY = primary.cy;
  float moveX = 0.0F, moveY = 0.0F;
  float rotation = 0.0F;
  float scaleX = 1.0F, scaleY = 1.0F;
  float cosR = 1.0F, sinR = 0.0F;
  float targetScale = primary.canvasScale;
  if (crossing) {
    primary.preview.outputName = desktop_widgets::outputBinding(editor.m_wayland->outputs(), output);
    targetScale = desktop_widgets::canvasScale(editor.m_snapshot.profile(), primary.preview, output);
  }
  const float ratio = targetScale / primary.canvasScale;
  if (mode == DragMode::Move) {
    const auto bounds = computeWidgetTransformBounds(
        primary.cx, primary.cy, primary.width * ratio, primary.height * ratio, 1.0F, draft->rotationRad
    );
    const float threshold = std::clamp(cell * 0.75F, 6.0F, 18.0F);
    // Keep the grabbed point under the pointer when crossing between different canvas scales.
    SnapAxis horizontal(
        x + (primary.cx - startSceneX) * ratio, bounds.aabbWidth, desktop_widgets::outputLogicalWidth(output), threshold
    );
    SnapAxis vertical(
        y + (primary.cy - startSceneY) * ratio, bounds.aabbHeight, desktop_widgets::outputLogicalHeight(output),
        threshold
    );
    if (snap) {
      for (const auto& [id, view] : target.views) {
        if (members.contains(id)) {
          continue;
        }
        const auto other = computeWidgetTransformBounds(
            view.cx, view.cy, view.intrinsicWidth, view.intrinsicHeight, 1.0F, view.transformNode->rotation()
        );
        horizontal.guide(other.left);
        horizontal.guide(view.cx);
        horizontal.guide(other.left + other.aabbWidth);
        vertical.guide(other.top);
        vertical.guide(view.cy);
        vertical.guide(other.top + other.aabbHeight);
      }
    }
    if (crossing || dx != 0.0F) {
      moveX = horizontal.snapped(snap ? cell : 0.0F) - primary.cx;
    }
    if (crossing || dy != 0.0F) {
      moveY = vertical.snapped(snap ? cell : 0.0F) - primary.cy;
    }
  } else if (mode == DragMode::Rotate && (dx != 0.0F || dy != 0.0F)) {
    const float start = std::atan2(startSceneY - pivotY, startSceneX - pivotX);
    const float current = std::atan2(y - pivotY, x - pivotX);
    float angle = draft->rotationRad + (current - start);
    if (snap) {
      angle = std::round(angle / kRotationSnap) * kRotationSnap;
    }
    rotation = normalizeAngle(angle - draft->rotationRad);
    cosR = std::cos(rotation);
    sinR = std::sin(rotation);
  } else if (mode == DragMode::Scale) {
    const float signX = corner % 2 == 0 ? -1.0F : 1.0F;
    const float signY = corner < 2 ? -1.0F : 1.0F;
    cosR = std::cos(draft->rotationRad);
    sinR = std::sin(draft->rotationRad);
    if (!editor.m_altHeld) {
      pivotX -= (cosR * signX * primary.width - sinR * signY * primary.height) * 0.5F;
      pivotY -= (sinR * signX * primary.width + cosR * signY * primary.height) * 0.5F;
    }
    // Measure deltas from the press, not the handle center: pressing off-center must not resize by itself.
    const auto scale = [&](float extent, float delta) {
      if (delta == 0.0F) {
        return 1.0F;
      }
      const float size = editor.m_altHeld ? std::abs(extent + delta * 2.0F) : extent + delta;
      return std::max(cell, snap ? std::round(size / cell) * cell : size) / extent;
    };
    scaleX = scale(primary.width, signX * (dx * cosR + dy * sinR));
    scaleY = scale(primary.height, signY * (dy * cosR - dx * sinR));
  }

  for (const auto& initial : editor.m_snapshot.widgets()) {
    const auto it = members.find(initial.id);
    if (it == members.end()) {
      continue;
    }
    auto& member = it->second;
    auto& preview = member.preview;
    preview.outputName = crossing ? primary.preview.outputName : initial.outputName;
    preview.anchor = initial.anchor;
    preview.offsetX = initial.offsetX;
    preview.offsetY = initial.offsetY;
    preview.rotationRad = initial.rotationRad;
    preview.boxWidth = initial.boxWidth;
    preview.boxHeight = initial.boxHeight;
    float cx = member.cx + moveX;
    float cy = member.cy + moveY;
    const float canvasScale = crossing ? targetScale : member.canvasScale;
    float width = member.width;
    float height = member.height;
    const float vx = member.cx - pivotX;
    const float vy = member.cy - pivotY;
    if (crossing) {
      cx += vx * (ratio - 1.0F);
      cy += vy * (ratio - 1.0F);
      width *= canvasScale / member.canvasScale;
      height *= canvasScale / member.canvasScale;
    } else if (rotation != 0.0F) {
      preview.rotationRad = normalizeAngle(initial.rotationRad + rotation);
      cx = pivotX + vx * cosR - vy * sinR;
      cy = pivotY + vx * sinR + vy * cosR;
    } else if (scaleX != 1.0F || scaleY != 1.0F) {
      // Scale around the same pivot and in the same local axes for every selected member.
      const float localX = (vx * cosR + vy * sinR) * scaleX;
      const float localY = (vy * cosR - vx * sinR) * scaleY;
      cx = pivotX + localX * cosR - localY * sinR;
      cy = pivotY + localX * sinR + localY * cosR;
      preview.boxWidth = std::max(1.0F, member.width * scaleX / canvasScale);
      preview.boxHeight = std::max(1.0F, member.height * scaleY / canvasScale);
      width = preview.boxWidth * canvasScale;
      height = preview.boxHeight * canvasScale;
    }
    const bool resized = width != member.width || height != member.height;
    const bool both = crossing || rotation != 0.0F || (initial.rotationRad != 0.0F && resized);
    const bool changedX = both || cx != member.cx || width != member.width;
    const bool changedY = both || cy != member.cy || height != member.height;
    desktop_widgets::placeWidget(
        preview, output, width, height, cx, cy, mode == DragMode::Move, changedX, changedY, canvasScale
    );
  }
}

void DesktopWidgetsEditor::updateDrag() {
  auto* source = findSurface(m_drag.surfaceOutputName);
  if (!source) {
    return;
  }
  const float dx = m_currentEventSceneX - m_drag.startSceneX;
  const float dy = m_currentEventSceneY - m_drag.startSceneY;
  if (m_drag.mode == DragMode::ToolbarMove || m_drag.mode == DragMode::InspectorMove) {
    const bool toolbar = m_drag.mode == DragMode::ToolbarMove;
    auto* panel = toolbar ? source->toolbar : source->inspector;
    if (panel) {
      auto& x = toolbar ? source->toolbarX : source->inspectorX;
      auto& y = toolbar ? source->toolbarY : source->inspectorY;
      auto& moved = toolbar ? source->toolbarMoved : source->inspectorMoved;
      moved = true;
      x = m_drag.initialX + dx;
      y = m_drag.initialY + dy;
      clampPosition(x, y, *source->surface, panel->width(), panel->height());
      panel->setPosition(x, y);
      source->surface->requestRedraw();
    }
    return;
  }
  if (m_drag.mode == DragMode::Lasso) {
    if (auto* box = source->lassoBox) {
      box->setVisible(std::abs(dx) >= 1.0F || std::abs(dy) >= 1.0F);
      box->setPosition(
          std::min(m_drag.startSceneX, m_currentEventSceneX), std::min(m_drag.startSceneY, m_currentEventSceneY)
      );
      box->setFrameSize(std::max(1.0F, std::abs(dx)), std::max(1.0F, std::abs(dy)));
      source->surface->requestRedraw();
    }
    return;
  }
  const auto* output = m_wayland->outputs().find(source->output);
  if (!output || m_drag.members.empty()) {
    return;
  }
  auto* target = source;
  float x = m_currentEventSceneX;
  float y = m_currentEventSceneY;
  if (m_drag.mode == DragMode::Move) {
    const double globalX = static_cast<double>(output->logicalX) + x;
    const double globalY = static_cast<double>(output->logicalY) + y;
    if (const auto* other = outputAtGlobalPoint(*m_wayland, globalX, globalY); other && other != output) {
      if (auto* overlay = findSurface(desktop_widgets::outputKey(*other));
          overlay && !desktop_widgets::outputBinding(m_wayland->outputs(), *other).empty()) {
        target = overlay;
        output = other;
        x = static_cast<float>(globalX - other->logicalX);
        y = static_cast<float>(globalY - other->logicalY);
      }
    }
  }
  const auto* previous = desktop_widgets::resolveStateOutput(*m_wayland, m_drag.members.at(m_drag.widgetId).preview);
  m_drag.transform(*this, *output, *target, x, y);
  if (previous != output) {
    requestLayout();
    return;
  }
  for (const auto& [id, member] : m_drag.members) {
    const auto it = target->views.find(id);
    if (it == target->views.end()) {
      continue;
    }
    if (m_drag.mode == DragMode::Scale) {
      it->second.widget->setBox(member.preview.boxWidth, member.preview.boxHeight);
    } else {
      applyViewState(it->second, member.preview);
    }
  }
  if (m_drag.mode == DragMode::Scale) {
    // Coalesce remeasurement to one pass per frame, preserving the captured handle.
    target->surface->requestLayout();
  } else {
    updateSelectionVisuals(*target);
    target->surface->requestRedraw();
  }
}

void DesktopWidgetsEditor::finishDrag() {
  if (m_drag.mode == DragMode::Lasso) {
    if (auto* source = findSurface(m_drag.surfaceOutputName)) {
      m_drag.selectLasso(*this, *source);
    }
    requestLayout();
  } else if (!m_drag.members.empty()) {
    for (auto& state : m_snapshot.widgets()) {
      const auto it = m_drag.members.find(state.id);
      if (it == m_drag.members.end()) {
        continue;
      }
      auto& preview = it->second.preview;
      if (state == preview) {
        continue;
      }
      if (const auto* output = desktop_widgets::resolveStateOutput(*m_wayland, preview)) {
        desktop_widgets::ensureCanvas(m_snapshot.profile(), preview, *output);
      }
      state.outputName = std::move(preview.outputName);
      state.anchor = preview.anchor;
      state.offsetX = preview.offsetX;
      state.offsetY = preview.offsetY;
      state.rotationRad = preview.rotationRad;
      state.boxWidth = preview.boxWidth;
      state.boxHeight = preview.boxHeight;
    }
    if (m_inspectorOpen) {
      requestLayout();
    }
  }
  m_drag = {};
}
