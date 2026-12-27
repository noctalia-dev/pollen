#include "app/pane_dividers.h"

#include "app/browser_window.h"
#include "app/page/browser_page.h"
#include "app/workspace_layout.h"
#include "core/input/key_symbols.h"
#include "cursor-shape-v1-client-protocol.h"
#include "platform/desktop_integration.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <linux/input-event-codes.h>
#include <memory>
#include <utility>

namespace {
  // Primary while dragging, Secondary for keyboard focus, Hover under the pointer.
  ColorSpec lineColor(bool dragging, const InputArea& divider) {
    if (dragging) {
      return colorSpecFromRole(ColorRole::Primary);
    }
    if (divider.focused() && InputDispatcher::keyboardModality()) {
      return focusRingColorSpec();
    }
    return interactionFill(colorSpecFromRole(ColorRole::OutlineVariant), interaction(divider.hovered(), false));
  }

  bool pressed(const InputArea* divider, const PointerEvent& event) {
    return divider
        && divider->visible()
        && divider->containsScenePoint(static_cast<float>(event.sx), static_cast<float>(event.sy))
        && event.type == PointerEvent::Type::Button
        && event.pressed
        && event.button == BTN_LEFT;
  }
} // namespace

InputArea* PaneDividers::addLine(Node& root, const char* focusKey, Box*& line) {
  auto divider = std::make_unique<InputArea>();
  divider->setParticipatesInLayout(false);
  divider->setZIndex(40);
  divider->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_COL_RESIZE);
  divider->setFocusable(true);
  divider->setTabFocusKey(std::format("window:{}:{}", m_window, focusKey));
  divider->setOnEnter([this](const auto&) { m_surface.requestLayout(); });
  divider->setOnLeave([this] { m_surface.requestLayout(); });
  divider->setOnKeyboardModalityChange([this] { m_surface.requestLayout(); });
  divider->addChild(ui::box({.out = &line, .fill = colorSpecFromRole(ColorRole::OutlineVariant), .width = 1.0F}));
  auto* area = divider.get();
  root.addChild(std::move(divider));
  return area;
}

void PaneDividers::build(Node& root) {
  m_split = addLine(root, "split", m_splitLine);
  m_split->setOnKeyDown([this](const InputArea::KeyData& key) {
    if (KeySymbol::isLeft(key.sym) || KeySymbol::isRight(key.sym)) {
      m_model.resize(
          m_window,
          m_model.visible(m_model.windows().at(m_window)).fraction + (KeySymbol::isLeft(key.sym) ? -0.025F : 0.025F)
      );
    } else if (key.sym == XKB_KEY_Home) {
      m_model.resize(m_window, 0.5F);
    }
    m_surface.requestLayout();
  });
  m_preview = addLine(root, "preview", m_previewLine);
  m_preview->setOnKeyDown([this](const InputArea::KeyData& key) {
    if (!key.pressed) {
      return;
    }
    auto& page = m_host.page(m_model.windows().at(m_window).active);
    if (KeySymbol::isLeft(key.sym) || KeySymbol::isRight(key.sym)) {
      page.savePreviewWidth(page.previewWidth() + (KeySymbol::isLeft(key.sym) ? 16 : -16));
    } else if (key.sym == XKB_KEY_Home) {
      page.savePreviewWidth(320);
    }
  });
}

PaneDividers::Areas
PaneDividers::layout(Renderer& renderer, const BrowserPage& active, const luciole::TabLayout& tab, LayoutRect body) {
  const bool split = tab.secondary != 0;
  const float right = body.x + body.width;
  const float previewBudget = body.width - kMinimumPaneWidth * (split ? 2.0F : 1.0F);
  const float previewWidth = active.previewVisible() && previewBudget >= kMinimumPreviewWidth
      ? std::min(static_cast<float>(m_previewWidth.value_or(active.previewWidth())), previewBudget)
      : 0;
  m_preview->setVisible(previewWidth > 0);
  m_previewLine->setFill(lineColor(m_previewWidth.has_value(), *m_preview));
  m_preview->arrange(renderer, {right - previewWidth - 3, body.y, 6, body.height});
  m_previewLine->arrange(renderer, {2.5F, 0, 1, body.height});

  const float content = std::max(1.0F, body.width - previewWidth);
  m_panes = {body.x, body.y, content, body.height};
  const float minimumPane = std::min(kMinimumPaneWidth, content * 0.5F);
  const float first = split ? std::clamp(content * tab.fraction, minimumPane, content - minimumPane) : content;
  m_split->setVisible(split);
  m_split->arrange(renderer, {body.x + first - 3, body.y, 6, body.height});
  m_splitLine->setFill(lineColor(m_splitStart.has_value(), *m_split));
  m_splitLine->arrange(renderer, {2.5F, 0, 1.0F, body.height});

  Areas areas{
      .panes =
          {LayoutRect{body.x, body.y, first, body.height},
           LayoutRect{body.x + first, body.y, content - first, body.height}},
      .preview = std::nullopt
  };
  if (previewWidth > 0) {
    areas.preview = LayoutRect{right - previewWidth, body.y, previewWidth, body.height};
  }
  return areas;
}

void PaneDividers::hide() {
  m_split->setVisible(false);
  m_preview->setVisible(false);
}

bool PaneDividers::press(const PointerEvent& event, BrowserPage& active) {
  if (pressed(m_preview, event)) {
    active.commitInlineRename();
    m_previewWidth = active.previewWidth();
    return true;
  }
  if (pressed(m_split, event)) {
    active.commitInlineRename();
    m_splitStart = m_model.visible(m_model.windows().at(m_window)).fraction;
    return true;
  }
  return false;
}

void PaneDividers::drag(const PointerEvent& event, BrowserPage& active) {
  const auto x = static_cast<float>(event.sx);
  if (m_previewWidth) {
    if (event.type == PointerEvent::Type::Motion) {
      m_previewWidth = std::clamp(static_cast<int>(std::lround(static_cast<float>(m_surface.width()) - x)), 208, 800);
      m_surface.requestLayout();
    } else if (event.type == PointerEvent::Type::Button && !event.pressed && event.button == BTN_LEFT) {
      active.savePreviewWidth(*m_previewWidth);
      m_previewWidth.reset();
    } else if (event.type == PointerEvent::Type::Leave) {
      m_previewWidth.reset();
      m_surface.requestLayout();
    }
    return;
  }
  if (event.type == PointerEvent::Type::Motion) {
    m_model.resize(m_window, (x - m_panes.x) / std::max(1.0F, m_panes.width));
    m_surface.requestLayout();
  }
  if (event.type == PointerEvent::Type::Button && !event.pressed && event.button == BTN_LEFT) {
    m_splitStart.reset();
  }
}

bool PaneDividers::cancel() {
  if (m_splitStart) {
    m_model.resize(m_window, *m_splitStart);
    m_splitStart.reset();
  } else if (m_previewWidth) {
    m_previewWidth.reset();
  } else {
    return false;
  }
  m_surface.requestLayout();
  return true;
}
