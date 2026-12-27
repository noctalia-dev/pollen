#include "app/page/zoom_controller.h"

#include "app/page/page_context.h"
#include "app/page/view_controller.h"
#include "browser/browser_controller.h"
#include "config/keybinds.h"
#include "config/settings.h"
#include "config/view_preference_writer.h"
#include "core/input/key_modifiers.h"
#include "ui/browser/file_view.h"
#include "ui/browser/file_view_metrics.h"
#include "ui/controls/miller_view.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <wayland-client-protocol.h>

ZoomController::ZoomController(
    PageContext& page, luciole::ViewPreferenceWriter& preferences, luciole::FileViewAdapter& listAdapter,
    luciole::FileViewAdapter& gridAdapter
)
    : m_page(page), m_preferences(preferences), m_listAdapter(listAdapter), m_gridAdapter(gridAdapter) {}

void ZoomController::load(const luciole::BrowserSettings& settings) {
  showGridSize(settings.gridIconSize);
  m_listSize = settings.listIconSize;
  m_millerSize = settings.millerIconSize;
}

void ZoomController::applySettings(
    const luciole::BrowserSettings& before, const luciole::BrowserSettings& settings, bool force
) {
  if (force || before.gridIconSize != settings.gridIconSize) {
    showGridSize(settings.gridIconSize);
    m_scroll = 0;
    m_page.browser().setDefaultIconSize(settings.gridIconSize);
  }
  if (force || before.listIconSize != settings.listIconSize) {
    m_listSize = settings.listIconSize;
    m_scroll = 0;
  }
  if (force || before.millerIconSize != settings.millerIconSize) {
    m_millerSize = settings.millerIconSize;
    m_scroll = 0;
  }
}

void ZoomController::showGridSize(int iconSize) {
  m_gridStep =
      static_cast<std::size_t>(std::ranges::find(luciole::kGridIconSizes, iconSize) - luciole::kGridIconSizes.begin());
}

float ZoomController::gridIconSize() const { return static_cast<float>(luciole::kGridIconSizes[m_gridStep]); }

float ZoomController::rowIconSize() const {
  return m_page.view().mode() == luciole::ViewMode::Miller
      ? luciole::millerRowIconSize(m_page.settings().presentation, m_millerSize)
      : luciole::fileRowIconSize(m_listSize);
}

bool ZoomController::key(const KeyboardEvent& event) {
  if (m_page.fileList() == nullptr) {
    return false;
  }
  int zoom = step();
  if (luciole::keybindMatches(luciole::KeybindCommand::ZoomIn, event.sym, event.modifiers)) {
    ++zoom;
  } else if (luciole::keybindMatches(luciole::KeybindCommand::ZoomOut, event.sym, event.modifiers)) {
    --zoom;
  } else if (luciole::keybindMatches(luciole::KeybindCommand::ZoomReset, event.sym, event.modifiers)) {
    m_scroll = 0;
    reset();
    return true;
  } else {
    return false;
  }
  m_scroll = 0;
  setStep(zoom);
  return true;
}

bool ZoomController::scroll(const PointerEvent& event, std::uint32_t modifiers) {
  // Columns zoom from anywhere over the columns, not only the focused one.
  Node* area =
      m_page.view().mode() == luciole::ViewMode::Miller ? static_cast<Node*>(&m_page.millerView()) : m_page.fileList();
  if (area == nullptr
      || !area->visible()
      || modifiers != KeyMod::Ctrl
      || event.axis != WL_POINTER_AXIS_VERTICAL_SCROLL) {
    m_scroll = 0;
    return false;
  }
  float localX = 0, localY = 0;
  if (!Node::mapFromScene(area, static_cast<float>(event.sx), static_cast<float>(event.sy), localX, localY)
      || localX < 0
      || localY < 0
      || localX >= area->width()
      || localY >= area->height()) {
    return false;
  }
  const double steps = event.axisValue120 != 0 ? event.axisValue120 / 120.0
      : event.axisDiscrete != 0                ? static_cast<double>(event.axisDiscrete)
                                               : event.axisValue / 15.0;
  if (!std::isfinite(steps)) {
    return true;
  }
  const auto limit = static_cast<double>(luciole::kGridIconSizes.size());
  m_scroll = std::clamp(m_scroll - steps, -limit, limit);
  const auto delta = static_cast<int>(m_scroll);
  m_scroll -= delta;
  setStep(step() + delta);
  return true;
}

int ZoomController::step() const {
  if (m_page.view().mode() == luciole::ViewMode::Grid) {
    return static_cast<int>(m_gridStep);
  }
  const auto size = static_cast<int>(rowIconSize());
  return static_cast<int>(std::ranges::find(luciole::kRowIconSizes, size) - luciole::kRowIconSizes.begin());
}

void ZoomController::setStep(int requested) {
  if (m_page.view().mode() == luciole::ViewMode::Grid) {
    setGridStep(requested);
    return;
  }
  const auto next = std::clamp(requested, 0, static_cast<int>(luciole::kRowIconSizes.size()) - 1);
  // Staying on the default size keeps the view on automatic sizing.
  if (next != step()) {
    setRowSize(luciole::kRowIconSizes[static_cast<std::size_t>(next)]);
  }
}

void ZoomController::setGridStep(int requested) {
  const auto zoom =
      static_cast<std::size_t>(std::clamp(requested, 0, static_cast<int>(luciole::kGridIconSizes.size()) - 1));
  if (zoom == m_gridStep) {
    return;
  }
  m_page.view().captureAnchor();
  m_listAdapter.onPointerCancel();
  m_gridAdapter.onPointerCancel();
  m_gridStep = zoom;
  if (m_page.choosing()) {
    m_preferences.submit({{luciole::BrowserPreference::ChooserGridIconSize, luciole::kGridIconSizes[m_gridStep]}});
  } else {
    m_preferences.saveGridIconSize(luciole::kGridIconSizes[m_gridStep]);
  }
  m_page.browser().setDefaultIconSize(static_cast<int>(gridIconSize()));
  m_page.requestSync();
}

void ZoomController::setRowSize(int size) {
  if (size == (m_page.view().mode() == luciole::ViewMode::Miller ? m_millerSize : m_listSize)) {
    return;
  }
  m_page.view().captureAnchor();
  m_listAdapter.onPointerCancel();
  m_gridAdapter.onPointerCancel();
  if (m_page.view().mode() == luciole::ViewMode::Miller) {
    m_millerSize = size;
    m_preferences.saveMillerIconSize(size);
  } else {
    m_listSize = size;
    if (m_page.choosing()) {
      m_preferences.submit({{luciole::BrowserPreference::ChooserListIconSize, size}});
    } else {
      m_preferences.saveListIconSize(size);
    }
  }
  m_page.requestSync();
}

void ZoomController::reset() {
  if (m_page.view().mode() == luciole::ViewMode::Grid) {
    setGridStep(
        static_cast<int>(
            std::ranges::find(luciole::kGridIconSizes, luciole::kDefaultGridIconSize) - luciole::kGridIconSizes.begin()
        )
    );
    return;
  }
  setRowSize(0);
}
