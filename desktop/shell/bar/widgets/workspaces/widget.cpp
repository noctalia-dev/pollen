#include "shell/bar/widgets/workspaces/widget.h"

#include "config/config_types.h"
#include "core/ui_phase.h"
#include "render/animation/animation_manager.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/wayland/foreign_toplevels.h"
#include "ui/builders.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <linux/input-event-codes.h>
#include <utility>
#include <wayland-client-protocol.h>

using namespace shell::workspaces;

WorkspacesWidget::WorkspacesWidget(
    umbriel::DesktopState& platform, WaylandConnection& wayland, ConfigService& config, wl_output* output,
    WorkspacesWidgetOptions options
)
    : m_platform(platform), m_wayland(wayland), m_output(output), m_options(std::move(options)),
      m_focusedApp(wayland.extension<ForeignToplevels>(), config, output, m_options.colorizeIcons, [this] {
        // The layout shows the icon only once it has a texture.
        layoutPills();
        requestRedraw();
      }) {}

void WorkspacesWidget::create() {
  auto container = ui::inputArea({});
  m_container = container.get();
  setRoot(std::move(container));
  // The workspace layout is cached while the workspace list and its contents stay the same.
  m_roundingConn = Style::cornerRadiusChanged().connect([this] {
    layoutPills();
    requestRedraw();
  });

  if (m_options.showsFocusedApp()) {
    m_appIconColorizeConn = shellAppIconColorizationChanged().connect([this] {
      m_iconColorizeRefreshPending = true;
      requestUpdate();
    });
  }
}

void WorkspacesWidget::doLayout(Renderer& renderer, float containerWidth, float containerHeight) {
  const bool wasVertical = m_frame.vertical;
  m_frame.vertical = containerHeight > containerWidth;
  if (wasVertical != m_frame.vertical) {
    m_rebuildPending = true;
    m_rebuildSnapshot.clear();
  }
  const std::uint64_t textMetricsGeneration = renderer.textMetricsGeneration();
  if (m_textMetricsGeneration != textMetricsGeneration) {
    m_textMetricsGeneration = textMetricsGeneration;
    m_rebuildPending = true;
  }
  if (m_rebuildPending) {
    rebuild(renderer);
    m_rebuildPending = false;
  }
}

void WorkspacesWidget::doUpdate(Renderer& renderer) {
  if (std::exchange(m_iconColorizeRefreshPending, false)) {
    const auto context = pillContext(renderer);
    for (auto& pill : m_pills) {
      pill.drawIcon(context, true);
    }
    root()->markPaintDirty();
  }

  auto current = shownWorkspaces();
  if (!m_cachedState.empty() && !current.empty() && !std::ranges::any_of(current, [](const State& state) {
        return state.workspace.active;
      })) {
    return;
  }

  const bool showWidget =
      std::ranges::any_of(current, [this](const State& state) { return !isHidden(state.workspace, m_options); });
  root()->setVisible(showWidget);
  root()->setParticipatesInLayout(showWidget);
  if (!showWidget) {
    m_rebuildSnapshot.clear();
    if (!m_cachedState.empty() || !m_pills.empty()) {
      m_cachedState.clear();
      clearPills();
      m_container->setFrameSize(0.0F, 0.0F);
      m_rebuildPending = true;
      root()->markLayoutDirty();
    }
    return;
  }

  auto change = compare(m_cachedState, current, m_options);
  if (m_options.showsFocusedApp() && m_focusedApp.update()) {
    change = std::max(change, Change::State);
  }
  if (m_rebuildPending
      && !m_pills.empty()
      && !std::ranges::equal(m_pills, m_cachedState, {}, &Pill::key, identityKey)) {
    change = Change::Structure;
  }

  if (change == Change::None) {
    if (m_options.focusedOutputOnly) {
      // Focus moving between two other outputs changes which workspace is styled as focused.
      wl_output* focusedOutput = m_platform.preferredInteractiveOutput();
      if (focusedOutput != m_lastFocusedOutput) {
        m_lastFocusedOutput = focusedOutput;
        retarget(renderer);
      }
    }
    return;
  }

  if (change == Change::Structure && m_rebuildSnapshot.empty()) {
    snapshotPills();
  }

  m_cachedState = std::move(current);

  if (change >= Change::Visibility) {
    m_rebuildPending = true;
    root()->markLayoutDirty();
  } else {
    retarget(renderer);
  }
}

// The workspaces of the selected monitors, in their order.
std::vector<State> WorkspacesWidget::shownWorkspaces() const {
  std::vector<State> current;
  const auto appendWorkspaces = [&](wl_output* output) {
    if (output == nullptr) {
      return;
    }
    for (const auto& workspace : m_platform.workspaces(output)) {
      current.push_back({.workspace = workspace, .output = output});
    }
  };

  if (m_options.monitors.empty()) {
    appendWorkspaces(m_output);
  } else {
    std::vector<wl_output*> selected;
    const auto addOutput = [&selected](wl_output* output) {
      if (output != nullptr && !std::ranges::contains(selected, output)) {
        selected.push_back(output);
      }
    };
    for (const auto& monitor : m_options.monitors) {
      // "*" selects every monitor, starting with the one hosting this bar.
      const bool all = monitor == "*";
      if (all) {
        addOutput(m_output);
      }
      for (const auto& output : m_wayland.outputs()) {
        if (all || outputMatchesSelector(monitor, output)) {
          addOutput(output.output);
        }
      }
    }
    for (auto* output : selected) {
      appendWorkspaces(output);
    }
  }
  return current;
}

void WorkspacesWidget::clearPills() {
  cancelAnimation();
  m_hoveredArea = nullptr;
  m_hoverOverlay = nullptr;
  while (!m_container->children().empty()) {
    m_container->removeChild(m_container->children().back().get());
  }
  m_pills.clear();
  m_flow.clear();
}

PillContext WorkspacesWidget::pillContext(Renderer& renderer) {
  return {
      .renderer = renderer,
      .options = m_options,
      .metrics = metrics(),
      .font = labelFont().sized((isMinimal() ? Style::fontSizeBody : Style::fontSizeMini) * fontScale()),
      .vertical = m_frame.vertical,
      .hasFocusedApp = m_options.showsFocusedApp() && m_focusedApp.present(),
      .focusedApp = m_focusedApp,
  };
}

void WorkspacesWidget::rebuild(Renderer& renderer) {
  uiAssertNotRendering("WorkspacesWidget::rebuild");
  clearPills();

  const auto context = pillContext(renderer);
  const auto entries = mergeEntries(m_cachedState, m_rebuildSnapshot, context.hasFocusedApp, m_options);
  const float gap = Style::spaceXs * m_contentScale;
  float labelHeight = context.font.size;
  float separatorLength = 0.0F;
  float separatorThickness = 0.0F;
  m_pills.reserve(entries.size());
  for (const auto& entry : entries) {
    m_flow.add(
        entry.snapshot != nullptr ? entry.snapshot->width : 0.0F,
        entry.snapshot != nullptr ? entry.snapshot->opacity : 0.0F
    );
    const auto& pill = m_pills.emplace_back(*m_container, context, entry);
    if (!pill.exiting()) {
      setClickHandler(pill);
      setHoverHandlers(*pill.area());
    }
    labelHeight = std::max(labelHeight, pill.labelHeight());
    const auto separator = pill.separatorSize();
    separatorLength = m_frame.vertical ? separator.height : separator.width;
    separatorThickness = m_frame.vertical ? separator.width : separator.height;
  }
  m_flow.setGap(m_options.separator.empty() ? gap : gap * 2.0F + separatorLength);
  m_frame.thickness = isMinimal() ? std::round(labelHeight + context.metrics.padding) : context.metrics.pillThickness;
  m_frame.crossSize = std::max(m_frame.thickness, separatorThickness);

  retargetFlow();
  if (m_rebuildSnapshot.empty()) {
    m_flow.finish();
  } else {
    m_flow.advance(0.0F);
  }
  m_rebuildSnapshot.clear();
  colorPills();
  layoutPills();
  const float extent = m_flow.extent();
  m_container->setFrameSize(
      m_frame.vertical ? m_frame.crossSize : extent, m_frame.vertical ? extent : m_frame.crossSize
  );

  // Only minimal style draws the translucent per-item hover overlay.
  if (m_options.changeColorOnHover && isMinimal() && barBackgroundSpec().hoverHighlight) {
    m_hoverOverlay = static_cast<Box*>(m_container->addChild(
        ui::box({
            .visible = false,
            .configure = [](Box& box) {
              box.setParticipatesInLayout(false);
              box.setHitTestVisible(false);
            },
        })
    ));
  }

  if (m_flow.moving()) {
    startAnimation();
  } else {
    finishAnimation();
  }
}

void WorkspacesWidget::setClickHandler(const Pill& pill) {
  pill.area()->setOnClick([this, output = pill.output(),
                           workspace = pill.workspace()](const InputArea::PointerData& data) {
    if (data.button == BTN_LEFT) {
      m_platform.activateWorkspace(output, workspace);
    }
  });
}

void WorkspacesWidget::setHoverHandlers(InputArea& area) {
  area.setOnEnter([this, &area](const InputArea::PointerData&) {
    if (m_options.changeColorOnHover) {
      setHovered(&area);
    }
  });
  area.setOnLeave([this, &area] {
    if (m_hoveredArea == &area) {
      setHovered(nullptr);
    }
  });
}

void WorkspacesWidget::setHovered(InputArea* area) {
  m_hoveredArea = area;
  colorPills();
  layoutHoverOverlay();
  animateHover(m_hoverOverlay, area != nullptr);
  requestRedraw();
}

void WorkspacesWidget::retargetFlow() {
  m_flow.retarget([this](std::size_t index) { return m_pills[index].targetLength(m_options); });
}

void WorkspacesWidget::updateContainerSize() {
  if (m_pills.empty()) {
    return;
  }
  float total = m_flow.extent();
  if (m_animId != 0) {
    // The container is not clipped: it must always enclose the pills, so reserve the larger of the
    // current and target bounds. Taking the max keeps a shrinking transition from clipping pills that
    // are still wide, and a growing one from snapping the bar wider than the pills have reached.
    total = std::max(total, m_flow.targetExtent());
  }
  const float nextWidth = m_frame.vertical ? m_frame.crossSize : total;
  const float nextHeight = m_frame.vertical ? total : m_frame.crossSize;
  const bool sizeChanged = m_container->width() != nextWidth || m_container->height() != nextHeight;
  m_container->setFrameSize(nextWidth, nextHeight);
  if (Node* bounds = layoutBoundsNode(); sizeChanged && bounds != nullptr) {
    bounds->markLayoutDirty();
    requestUpdate();
  }
}

void WorkspacesWidget::retarget(Renderer& renderer) {
  if (m_pills.size() != m_cachedState.size() || std::ranges::any_of(m_pills, &Pill::exiting)) {
    scheduleRebuildFromSnapshot();
    return;
  }

  const auto context = pillContext(renderer);
  for (auto& pill : m_pills) {
    const auto state = std::ranges::find(m_cachedState, pill.key(), identityKey);
    if (state == m_cachedState.end()) {
      scheduleRebuildFromSnapshot();
      return;
    }
    pill.update(context, *state, static_cast<std::size_t>(state - m_cachedState.begin()));
    setClickHandler(pill);
  }
  colorPills();

  m_flow.startFromCurrent();
  retargetFlow();
  if (isMinimal()) {
    m_flow.finish();
    layoutPills();
    updateContainerSize();
    root()->markPaintDirty();
    return;
  }
  layoutPills();
  startAnimation();
}

void WorkspacesWidget::startAnimation() {
  cancelAnimation();
  requestFrameTick();
  requestRedraw();
  m_animId = m_animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animNormal), Easing::EaseOutCubic,
      [this](float t) {
        m_flow.advance(t);
        layoutPills();
        updateContainerSize();
        root()->markPaintDirty();
      },
      [this] { finishAnimation(); }, this
  );

  // Reserve final bounds before the first animated frame to avoid one-frame overflow.
  updateContainerSize();
  root()->markPaintDirty();
}

void WorkspacesWidget::cancelAnimation() {
  if (m_animId != 0) {
    m_animations->cancel(m_animId);
  }
  m_animId = 0;
}

void WorkspacesWidget::finishAnimation() {
  m_animId = 0;
  if (std::ranges::none_of(m_pills, &Pill::exiting)) {
    return;
  }
  for (std::size_t i = m_pills.size(); i-- > 0;) {
    if (m_pills[i].exiting()) {
      m_pills[i].remove(*m_container);
      m_pills.erase(m_pills.begin() + static_cast<std::ptrdiff_t>(i));
      m_flow.erase(i);
    }
  }
  m_flow.place();
  layoutPills();
  updateContainerSize();
  requestUpdate();
}

void WorkspacesWidget::snapshotPills() {
  m_rebuildSnapshot.clear();
  if (isMinimal()) {
    return;
  }
  m_rebuildSnapshot.reserve(m_pills.size());
  for (std::size_t i = 0; i < m_pills.size(); ++i) {
    if (!m_pills[i].key().empty()) {
      m_rebuildSnapshot.push_back(m_pills[i].snapshot(m_flow[i]));
    }
  }
}

void WorkspacesWidget::scheduleRebuildFromSnapshot() {
  if (m_rebuildSnapshot.empty()) {
    snapshotPills();
  }
  m_rebuildPending = true;
  root()->markLayoutDirty();
}

void WorkspacesWidget::colorPills() {
  for (auto& pill : m_pills) {
    const bool focused = pill.workspace().active
        && (!m_options.focusedOutputOnly || m_platform.preferredInteractiveOutput() == pill.output());
    pill.setColors(m_options, focused, pill.area() == m_hoveredArea);
  }
}

void WorkspacesWidget::layoutPills() {
  const auto sizes = metrics();
  for (std::size_t i = 0; i < m_pills.size(); ++i) {
    const auto& slot = m_flow[i];
    m_pills[i].layout(m_frame, sizes, slot, m_flow.gap(), resolvedBarBackgroundRadius(slot.width, m_frame.thickness));
  }
  layoutHoverOverlay();
}

void WorkspacesWidget::layoutHoverOverlay() {
  if (m_hoverOverlay == nullptr || m_hoveredArea == nullptr) {
    return;
  }
  // A pill's area has the same bounds as the overlay.
  m_hoverOverlay->setRadius(resolvedBarBackgroundRadius(m_hoveredArea->width(), m_hoveredArea->height()));
  m_hoverOverlay->setPosition(m_hoveredArea->x(), m_hoveredArea->y());
  m_hoverOverlay->setFrameSize(m_hoveredArea->width(), m_hoveredArea->height());
}

WorkspacesWidget::~WorkspacesWidget() { cancelAnimation(); }
