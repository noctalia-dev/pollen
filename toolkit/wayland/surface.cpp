#include "wayland/surface.h"

#include "core/application_identity.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "fractional-scale-v1-client-protocol.h"
#include "render/animation/animation_manager.h"
#include "render/render_context.h"
#include "render/scene/node.h"
#include "util/sys_utils.h"
#include "viewporter-client-protocol.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>
#include <ranges>
#include <string>
#include <string_view>
#include <typeinfo>
#include <unordered_map>
#include <utility>

namespace {

  constexpr Logger kLog("surface");
  constexpr float kSlowSurfaceOperationDebugMs = 50.0F;
  constexpr float kSlowSurfaceOperationWarnMs = 1000.0F;

  const wl_callback_listener kFrameListener = {
      .done = &Surface::handleFrameDone,
  };

  void surfaceEnter(void* data, wl_surface* surface, wl_output* output) {
    auto* self = static_cast<Surface*>(data);
    self->onSurfaceOutputEnter(surface, output);
  }

  void surfaceLeave(void* data, wl_surface* surface, wl_output* output) {
    auto* self = static_cast<Surface*>(data);
    self->onSurfaceOutputLeave(surface, output);
  }

  const wl_surface_listener kSurfaceListener = {
      .enter = surfaceEnter,
      .leave = surfaceLeave,
      .preferred_buffer_scale = nullptr,
      .preferred_buffer_transform = nullptr,
  };

  void preferredFractionalScale(void* data, wp_fractional_scale_v1* /*fractionalScale*/, std::uint32_t scale) {
    auto* self = static_cast<Surface*>(data);
    self->onPreferredFractionalScale(scale);
  }

  const wp_fractional_scale_v1_listener kFractionalScaleListener = {
      .preferred_scale = preferredFractionalScale,
  };

  constexpr std::uint32_t kFractionalScaleDenominator = 120U;

  std::uint32_t scaledExtentForNumerator(std::uint32_t logical, std::uint32_t numerator) noexcept {
    if (logical == 0) {
      return 0;
    }
    const auto safeNumerator = static_cast<std::uint64_t>(std::max(kFractionalScaleDenominator, numerator));
    const std::uint64_t pixels =
        (static_cast<std::uint64_t>(logical) * safeNumerator + (kFractionalScaleDenominator - 1U))
        / kFractionalScaleDenominator;
    return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(pixels, 1U, std::numeric_limits<std::uint32_t>::max()));
  }

  std::vector<Surface*>& pendingRenderQueue() {
    static std::vector<Surface*> queue;
    return queue;
  }

  std::vector<Surface*>& pendingFrameWorkQueue() {
    static std::vector<Surface*> queue;
    return queue;
  }

  // Keep the current batch visible to cancellation. Callbacks may destroy later surfaces or queue more work.
  void drainQueue(std::vector<Surface*>& queue, void (Surface::*process)()) {
    const auto count = queue.size();
    for (std::size_t i = 0; i < count; ++i) {
      if (auto* surface = std::exchange(queue[i], nullptr)) {
        (surface->*process)();
      }
    }
    queue.erase(queue.begin(), queue.begin() + static_cast<std::ptrdiff_t>(count));
  }

  bool idleProfileEnabled() {
    static const bool enabled = SysUtils::isEnvFlagOn(applicationEnvVar("IDLE_PROFILE").c_str());
    return enabled;
  }

  bool blurTraceEnabled() {
    static const bool enabled = SysUtils::isEnvFlagOn(applicationEnvVar("BLUR_TRACE").c_str());
    return enabled;
  }

  std::string_view surfaceTraceName(const Surface& surface) {
    const auto& name = surface.debugName();
    if (name.empty()) {
      return "surface";
    }
    return name;
  }

  void traceSurfaceEvent(const Surface& surface, std::string_view event) {
    if (!blurTraceEnabled()) {
      return;
    }

    kLog.debug(
        "blur-trace {} name={} self={} wl={} phase={} running={} logical={}x{} buffer={}x{} scale={:.3F}", event,
        surfaceTraceName(surface), static_cast<const void*>(&surface), static_cast<const void*>(surface.wlSurface()),
        uiPhaseName(currentUiPhase()), surface.isRunning(), surface.width(), surface.height(),
        surface.bufferWidthFor(surface.width()), surface.bufferHeightFor(surface.height()),
        surface.effectiveBufferScale()
    );
  }

  struct SurfaceProfileState {
    SurfaceIdleProfileEntry total;
    std::unordered_map<const Surface*, SurfaceIdleProfileEntry> surfaces;
  };

  SurfaceProfileState& surfaceProfileState() {
    static SurfaceProfileState state;
    return state;
  }

  enum class SurfaceProfileEvent : std::uint8_t {
    RequestUpdate,
    RequestUpdateOnly,
    RequestLayout,
    RequestRedraw,
    QueueFrameWork,
    ProcessFrameWork,
    QueueRender,
    ProcessQueuedRender,
    PrepareCallback,
    FrameTick,
    AnimationTick,
    UpdateCallback,
    Render,
  };

  void addSurfaceProfileEvent(SurfaceIdleProfileEntry& entry, SurfaceProfileEvent event, double ms) {
    switch (event) {
    case SurfaceProfileEvent::RequestUpdate:
      ++entry.requestUpdate;
      break;
    case SurfaceProfileEvent::RequestUpdateOnly:
      ++entry.requestUpdateOnly;
      break;
    case SurfaceProfileEvent::RequestLayout:
      ++entry.requestLayout;
      break;
    case SurfaceProfileEvent::RequestRedraw:
      ++entry.requestRedraw;
      break;
    case SurfaceProfileEvent::QueueFrameWork:
      ++entry.queuedFrameWork;
      break;
    case SurfaceProfileEvent::ProcessFrameWork:
      ++entry.processedFrameWork;
      break;
    case SurfaceProfileEvent::QueueRender:
      ++entry.queuedRenders;
      break;
    case SurfaceProfileEvent::ProcessQueuedRender:
      ++entry.processedQueuedRenders;
      break;
    case SurfaceProfileEvent::PrepareCallback:
      ++entry.prepareCallbacks;
      entry.prepareMs += ms;
      break;
    case SurfaceProfileEvent::FrameTick:
      ++entry.frameTicks;
      entry.frameTickMs += ms;
      break;
    case SurfaceProfileEvent::AnimationTick:
      ++entry.animationTicks;
      entry.animationMs += ms;
      break;
    case SurfaceProfileEvent::UpdateCallback:
      ++entry.updateCallbacks;
      entry.updateMs += ms;
      break;
    case SurfaceProfileEvent::Render:
      ++entry.renders;
      entry.renderMs += ms;
      break;
    }
  }

  void recordSurfaceProfileEvent(const Surface& surface, SurfaceProfileEvent event, double ms = 0.0) {
    if (!idleProfileEnabled()) {
      return;
    }

    auto& state = surfaceProfileState();
    addSurfaceProfileEvent(state.total, event, ms);

    auto& entry = state.surfaces[&surface];
    if (entry.label.empty()) {
      entry.label = std::format(
          "{}@{:x} {}x{}", typeid(surface).name(), reinterpret_cast<std::uintptr_t>(&surface), surface.width(),
          surface.height()
      );
    }
    addSurfaceProfileEvent(entry, event, ms);
  }

  template <typename Fn> float elapsedMs(Fn&& fn) {
    const auto start = std::chrono::steady_clock::now();
    fn();
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
  }

  template <typename... Args> void logSlowSurfaceOperation(float ms, std::format_string<Args...> fmt, Args&&... args) {
    if (ms >= kSlowSurfaceOperationWarnMs) {
      kLog.warn(fmt, std::forward<Args>(args)...);
    } else if (ms >= kSlowSurfaceOperationDebugMs) {
      kLog.debug(fmt, std::forward<Args>(args)...);
    }
  }

  std::string outputLabelForSurface(const WaylandConnection& connection, wl_surface* surface) {
    wl_output* wlOutput = connection.outputForSurface(surface);
    const WaylandOutput* output = connection.findOutputByWl(wlOutput);
    if (output == nullptr) {
      return "unknown";
    }
    if (!output->connectorName.empty()) {
      return output->connectorName;
    }
    return std::format("#{}", output->name);
  }

  class ScopedBoolFlag {
  public:
    explicit ScopedBoolFlag(bool& flag) noexcept : m_flag(flag) { m_flag = true; }
    ~ScopedBoolFlag() { m_flag = false; }

    ScopedBoolFlag(const ScopedBoolFlag&) = delete;
    ScopedBoolFlag& operator=(const ScopedBoolFlag&) = delete;

  private:
    bool& m_flag;
  };

} // namespace

Surface::Surface(WaylandConnection& connection) : m_connection(connection) {
  m_renderTarget.setBeforePresent([this](std::uint32_t bufferWidth, std::uint32_t bufferHeight) {
    applyViewportSource(bufferWidth, bufferHeight);
  });
  m_renderTarget.setPresentFailed([this] { clearViewportSource(); });
}

Surface::~Surface() {
  cancelQueuedFrameWork();
  cancelQueuedRender();
  m_invalidationToken.reset();
  setSceneRoot(nullptr);
  destroySurface();
}

bool Surface::isRunning() const noexcept { return m_running; }

void Surface::setDebugName(std::string name) { m_debugName = std::move(name); }

std::uint32_t Surface::effectiveScaleNumerator() const noexcept {
  const auto integerNumerator = static_cast<std::uint32_t>(std::max(1, m_bufferScale)) * kFractionalScaleDenominator;
  if (m_fractionalScale != nullptr && m_viewport != nullptr) {
    if (m_preferredScaleNumerator > 0) {
      return std::max(kFractionalScaleDenominator, m_preferredScaleNumerator);
    }
    if (m_configuredScaleNumerator > 0) {
      return std::max(kFractionalScaleDenominator, m_configuredScaleNumerator);
    }
  }
  return integerNumerator;
}

float Surface::effectiveBufferScale() const noexcept {
  return static_cast<float>(effectiveScaleNumerator()) / static_cast<float>(kFractionalScaleDenominator);
}

void Surface::setConfiguredScaleNumerator(std::uint32_t numerator) noexcept {
  if (numerator == 0 || numerator == m_configuredScaleNumerator) {
    return;
  }
  m_configuredScaleNumerator = numerator;
  m_renderTarget.setContentScale(effectiveBufferScale());
}

void Surface::updateOutputScale(std::int32_t bufferScale, std::uint32_t configuredScaleNumerator) {
  const std::int32_t nextBufferScale = std::max(1, bufferScale);
  const std::uint32_t nextConfiguredScaleNumerator = std::max(1U, configuredScaleNumerator);
  if (nextBufferScale == m_bufferScale && nextConfiguredScaleNumerator == m_configuredScaleNumerator) {
    return;
  }

  const float previousScale = effectiveBufferScale();
  m_bufferScale = nextBufferScale;
  m_configuredScaleNumerator = nextConfiguredScaleNumerator;
  m_renderTarget.setContentScale(effectiveBufferScale());

  if (m_configured && std::abs(effectiveBufferScale() - previousScale) > 0.0001F) {
    onScaleChanged();
  }
}

std::uint32_t Surface::bufferWidthFor(std::uint32_t logicalWidth) const noexcept {
  return scaledExtentForNumerator(logicalWidth, effectiveScaleNumerator());
}

std::uint32_t Surface::bufferHeightFor(std::uint32_t logicalHeight) const noexcept {
  return scaledExtentForNumerator(logicalHeight, effectiveScaleNumerator());
}

void Surface::handleFrameDone(void* data, wl_callback* callback, std::uint32_t callbackData) {
  auto* self = static_cast<Surface*>(data);
  (void)callbackData;

  if (callback != nullptr) {
    wl_callback_destroy(callback);
  }

  self->m_frameCallback = nullptr;

  float deltaMs = 0.0F;
  const auto now = std::chrono::steady_clock::now();
  if (self->m_lastFrameAt.has_value()) {
    deltaMs = std::chrono::duration<float, std::milli>(now - *self->m_lastFrameAt).count();
  }
  self->m_lastFrameAt = now;

  const bool activeAnimations = self->m_animationManager != nullptr && self->m_animationManager->hasActive();
  const bool runFrameTick = self->m_frameCallbackShouldTick || self->m_frameTickPending || activeAnimations;
  self->m_frameCallbackShouldTick = false;

  const bool invalidated =
      self->m_sceneRoot != nullptr && (self->m_sceneRoot->paintDirty() || self->m_sceneRoot->layoutDirty());
  const bool hasPendingWork =
      runFrameTick || self->m_updateRequested || self->m_layoutRequested || self->m_redrawRequested || invalidated;
  if (hasPendingWork) {
    self->queueFrameWork(runFrameTick, deltaMs);
  }

  // Keep this last: a derived callback may schedule teardown of its owning surface.
  self->onFrameCallbackDone();
}

void Surface::onSurfaceOutputEnter(wl_surface* surface, wl_output* output) {
  if (surface != m_surface || output == nullptr) {
    return;
  }
  m_connection.notifySurfaceOutputEnter(surface, output);
  if (m_outputChangedCallback) {
    m_outputChangedCallback(output);
  }

  const WaylandOutput* outputInfo = m_connection.findOutputByWl(output);
  if (outputInfo == nullptr) {
    return;
  }

  updateOutputScale(outputInfo->scale, static_cast<std::uint32_t>(std::max(1, outputInfo->configuredScaleNumerator)));
}

void Surface::onSurfaceOutputLeave(wl_surface* surface, wl_output* output) {
  if (surface != m_surface || output == nullptr) {
    return;
  }
  m_connection.notifySurfaceOutputLeave(surface, output);
  if (m_outputChangedCallback) {
    m_outputChangedCallback(m_connection.outputForSurface(m_surface));
  }
}

bool Surface::createWlSurface() {
  m_surface = wl_compositor_create_surface(m_connection.compositor());
  if (m_surface == nullptr) {
    return false;
  }
  traceSurfaceEvent(*this, "create-wl-surface");
  wl_surface_add_listener(m_surface, &kSurfaceListener, this);

  initializeSurfaceScaleProtocol();

  if (m_renderContext != nullptr) {
    m_renderTarget.create(m_surface, *m_renderContext);
    m_renderTarget.setContentScale(effectiveBufferScale());
  }
  return true;
}

void Surface::onConfigure(std::uint32_t width, std::uint32_t height) {
  m_width = width;
  m_height = height;
  m_configured = true;
  traceSurfaceEvent(*this, "configure");

  const float resizeMs = elapsedMs([this] {
    m_renderTarget.setContentScale(effectiveBufferScale());
    applySurfaceScaleState();
    resizeRenderTarget();
  });
  logSlowSurfaceOperation(
      resizeMs, "surface configure resize took {:.1F}ms ({}, {}x{} logical)", resizeMs, static_cast<const void*>(this),
      m_width, m_height
  );

  if (m_configureCallback) {
    const float callbackMs = elapsedMs([this] { m_configureCallback(m_width, m_height); });
    logSlowSurfaceOperation(
        callbackMs, "surface configure callback took {:.1F}ms ({}, {}x{} logical)", callbackMs,
        static_cast<const void*>(this), m_width, m_height
    );
  }
  m_redrawRequested = true;
  queueFrameWork();
}

void Surface::onFrameCallbackDone() {}

void Surface::setConfigureCallback(ConfigureCallback callback) { m_configureCallback = std::move(callback); }

void Surface::setPrepareFrameCallback(PrepareFrameCallback callback) { m_prepareFrameCallback = std::move(callback); }

void Surface::setUpdateCallback(UpdateCallback callback) { m_updateCallback = std::move(callback); }

void Surface::setFrameTickCallback(FrameTickCallback callback) { m_frameTickCallback = std::move(callback); }

void Surface::holdFirstFrameUntil(FirstFrameGate gate) { m_firstFrameGate = std::move(gate); }

void Surface::setScaleChangedCallback(ScaleChangedCallback callback) { m_scaleChangedCallback = std::move(callback); }

void Surface::setOutputChangedCallback(OutputChangedCallback callback) {
  m_outputChangedCallback = std::move(callback);
}

void Surface::setSceneRoot(Node* root) {
  if (m_sceneRoot == root) {
    return;
  }
  m_sceneRoot = root;
  if (m_sceneRoot == nullptr) {
    return;
  }

  const std::weak_ptr<InvalidationToken> token = m_invalidationToken;
  m_sceneRoot->setInvalidationCallback([this, token](NodeInvalidation invalidation) {
    if (token.expired()) {
      return;
    }
    const UiPhase phase = currentUiPhase();
    if (m_inPrepareFrame || phase != UiPhase::Idle) {
      return;
    }

    if (invalidation == NodeInvalidation::Layout) {
      requestLayout();
    } else {
      requestRedraw();
    }
  });
}

void Surface::setRenderContext(RenderContext* ctx) {
  if (m_renderContext == ctx && (ctx == nullptr || m_surface == nullptr || m_renderTarget.surfaceTarget() != nullptr)) {
    return;
  }

  m_renderContext = ctx;
  m_renderTarget.destroy();

  if (m_surface != nullptr && m_renderContext != nullptr) {
    m_renderTarget.create(m_surface, *m_renderContext);
    m_renderTarget.setContentScale(effectiveBufferScale());
    resizeRenderTarget();
  }
}

void Surface::setOverlayNode(Node* node) {
  if (m_overlayNode == node) {
    return;
  }
  m_overlayNode = node;
  requestRedraw();
}

void Surface::initializeSurfaceScaleProtocol() {
  if (m_surface == nullptr || !m_connection.hasFractionalScale()) {
    return;
  }

  auto* viewporter = m_connection.viewporter();
  auto* fractionalScaleManager = m_connection.fractionalScaleManager();
  if (viewporter == nullptr || fractionalScaleManager == nullptr) {
    return;
  }

  m_viewport = wp_viewporter_get_viewport(viewporter, m_surface);
  m_fractionalScale = wp_fractional_scale_manager_v1_get_fractional_scale(fractionalScaleManager, m_surface);
  if (m_fractionalScale != nullptr) {
    wp_fractional_scale_v1_add_listener(m_fractionalScale, &kFractionalScaleListener, this);
  }

  // Fractional-scale-v1 requires wl_surface buffer scale to remain 1; viewport
  // destination keeps the surface-local size equal to the role configure size.
  wl_surface_set_buffer_scale(m_surface, 1);
}

void Surface::applySurfaceScaleState() {
  if (m_surface == nullptr) {
    return;
  }

  if (m_fractionalScale != nullptr && m_viewport != nullptr) {
    wl_surface_set_buffer_scale(m_surface, 1);
    if (m_width > 0 && m_height > 0) {
      constexpr auto kMaxViewportExtent = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());
      if (m_width > kMaxViewportExtent || m_height > kMaxViewportExtent) {
        kLog.warn("skipping viewport destination with out-of-range size {}x{}", m_width, m_height);
      } else {
        wp_viewport_set_destination(
            m_viewport, static_cast<std::int32_t>(m_width), static_cast<std::int32_t>(m_height)
        );
      }
    }
    return;
  }

  wl_surface_set_buffer_scale(m_surface, std::max(1, m_bufferScale));
}

void Surface::applyViewportSource(std::uint32_t bufferWidth, std::uint32_t bufferHeight) {
  // The source rect must fit the buffer it is committed with, so the backend sets it right before the swap, sized
  // from that swap's actual buffer; any earlier commit (popup resize, frame callback) would apply it to the old one.
  constexpr auto kMaxFixedExtent = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max() >> 8);
  if (m_viewport == nullptr
      || m_fractionalScale == nullptr
      || m_width == 0
      || m_height == 0
      || bufferWidth == 0
      || bufferHeight == 0
      || bufferWidth > kMaxFixedExtent
      || bufferHeight > kMaxFixedExtent) {
    clearViewportSource();
    return;
  }
  // Crop the ceiled buffer to the exact logical*scale extent so the compositor
  // scales at a constant ratio across resizes instead of stretching the rounded buffer.
  const double exactScale =
      static_cast<double>(effectiveScaleNumerator()) / static_cast<double>(kFractionalScaleDenominator);
  const auto maxSrcW = static_cast<double>(bufferWidth);
  const auto maxSrcH = static_cast<double>(bufferHeight);
  const wl_fixed_t maxFixedW = wl_fixed_from_int(static_cast<int>(bufferWidth));
  const wl_fixed_t maxFixedH = wl_fixed_from_int(static_cast<int>(bufferHeight));
  const wl_fixed_t srcW = std::clamp(
      wl_fixed_from_double(std::min(static_cast<double>(m_width) * exactScale, maxSrcW)), wl_fixed_from_int(1),
      maxFixedW
  );
  const wl_fixed_t srcH = std::clamp(
      wl_fixed_from_double(std::min(static_cast<double>(m_height) * exactScale, maxSrcH)), wl_fixed_from_int(1),
      maxFixedH
  );
  // Unset the source rect when it covers the full buffer.
  if (srcW == maxFixedW && srcH == maxFixedH) {
    clearViewportSource();
    return;
  }
  if (srcW == m_viewportSourceWidth && srcH == m_viewportSourceHeight) {
    return;
  }
  m_viewportSourceWidth = srcW;
  m_viewportSourceHeight = srcH;
  wp_viewport_set_source(m_viewport, wl_fixed_from_int(0), wl_fixed_from_int(0), srcW, srcH);
}

void Surface::clearViewportSource() {
  if (m_viewport == nullptr || (m_viewportSourceWidth == 0 && m_viewportSourceHeight == 0)) {
    return;
  }
  m_viewportSourceWidth = 0;
  m_viewportSourceHeight = 0;
  const wl_fixed_t unset = wl_fixed_from_int(-1);
  wp_viewport_set_source(m_viewport, unset, unset, unset, unset);
}

void Surface::resizeRenderTarget() {
  if (m_renderContext == nullptr || m_width == 0 || m_height == 0) {
    return;
  }

  if (m_surface != nullptr && m_renderTarget.surfaceTarget() == nullptr) {
    m_renderTarget.create(m_surface, *m_renderContext);
  }

  const auto bufferWidth = bufferWidthFor(m_width);
  const auto bufferHeight = bufferHeightFor(m_height);

  m_renderTarget.setLogicalSize(m_width, m_height);
  if (m_renderTarget.bufferWidth() == bufferWidth
      && m_renderTarget.bufferHeight() == bufferHeight
      && m_renderTarget.isReady()) {
    return;
  }
  m_renderTarget.resize(bufferWidth, bufferHeight);
}

void Surface::onPreferredFractionalScale(std::uint32_t numerator) {
  if (numerator == 0 || numerator == m_preferredScaleNumerator) {
    return;
  }

  m_preferredScaleNumerator = numerator;
  const float preferredScale = std::max(1.0F, static_cast<float>(numerator) / 120.0F);
  kLog.debug(
      "fractional scale preferred output={} surface={} scale={:.3F} raw={}/120 logical={}x{} buffer={}x{}",
      outputLabelForSurface(m_connection, m_surface), static_cast<const void*>(m_surface), preferredScale, numerator,
      m_width, m_height, bufferWidthFor(m_width), bufferHeightFor(m_height)
  );
  // Seed target scale before first configure so the first frame is sharp.
  m_renderTarget.setContentScale(effectiveBufferScale());
  if (!m_configured) {
    return;
  }

  onScaleChanged();
}

void Surface::onScaleChanged() {
  m_renderTarget.setContentScale(effectiveBufferScale());
  applySurfaceScaleState();
  resizeRenderTarget();
  requestLayout();
  requestRedraw();
  if (m_scaleChangedCallback) {
    m_scaleChangedCallback(effectiveBufferScale());
  }
}

void Surface::setInputRegion(const std::vector<InputRect>& rects) {
  if (m_surface == nullptr) {
    return;
  }

  wl_region* region = wl_compositor_create_region(m_connection.compositor());
  if (region == nullptr) {
    return;
  }

  for (const auto& r : rects) {
    wl_region_add(region, r.x, r.y, r.width, r.height);
  }

  wl_surface_set_input_region(m_surface, region);
  wl_region_destroy(region);
}

void Surface::setOpaque(bool opaque) {
  if (m_surface == nullptr || m_opaque == opaque) {
    return;
  }
  if (!opaque) {
    wl_surface_set_opaque_region(m_surface, nullptr);
    m_opaque = false;
    return;
  }
  wl_region* region = wl_compositor_create_region(m_connection.compositor());
  if (region == nullptr) {
    return;
  }
  // The compositor clips the region to the surface, so it stays valid across resizes.
  wl_region_add(region, 0, 0, std::numeric_limits<std::int32_t>::max(), std::numeric_limits<std::int32_t>::max());
  wl_surface_set_opaque_region(m_surface, region);
  wl_region_destroy(region);
  m_opaque = true;
}

void Surface::traceEvent(std::string_view event) const { traceSurfaceEvent(*this, event); }

void Surface::requestUpdate() {
  recordSurfaceProfileEvent(*this, SurfaceProfileEvent::RequestUpdate);
  m_updateRequested = true;
  m_layoutRequested = true;
  kickFrameLoop();
}

void Surface::discardPendingFrameCallback() {
  if (m_frameCallback == nullptr) {
    return;
  }

  // Carry the in-flight callback's tick intent to the replacement callback.
  // Queued frame work and pending update/layout/redraw state remain untouched.
  m_nextFrameCallbackShouldTick = m_nextFrameCallbackShouldTick || m_frameCallbackShouldTick;
  m_frameCallbackShouldTick = false;
  wl_callback_destroy(m_frameCallback);
  m_frameCallback = nullptr;
}

void Surface::requestUpdateOnly() {
  recordSurfaceProfileEvent(*this, SurfaceProfileEvent::RequestUpdateOnly);
  m_updateRequested = true;
  kickFrameLoop();
}

void Surface::requestLayout() {
  recordSurfaceProfileEvent(*this, SurfaceProfileEvent::RequestLayout);
  m_layoutRequested = true;
  kickFrameLoop();
}

void Surface::requestRedraw() {
  recordSurfaceProfileEvent(*this, SurfaceProfileEvent::RequestRedraw);
  if (m_frameTickCallback != nullptr) {
    m_nextFrameCallbackShouldTick = true;
  }
  m_redrawRequested = true;
  kickFrameLoop();
}

void Surface::requestFrameTick() {
  if (!m_running || !m_configured) {
    return;
  }

  float deltaMs = 0.0F;
  const auto now = std::chrono::steady_clock::now();
  if (m_lastFrameAt.has_value()) {
    deltaMs = std::chrono::duration<float, std::milli>(now - *m_lastFrameAt).count();
  }

  if (m_frameCallback != nullptr || m_inFrameHandler || m_inPrepareFrame) {
    // Defer to handleFrameDone / the next drain, but keep the tick intent so
    // coalesced spectrum callbacks are not lost while a frame is in flight.
    m_frameTickPending = true;
    m_pendingFrameDeltaMs = deltaMs;
    return;
  }

  m_lastFrameAt = now;
  queueFrameWork(true, deltaMs);
}

void Surface::renderNow() {
  if (m_running && m_configured) {
    cancelQueuedFrameWork();
    cancelQueuedRender();
    preparePendingFrame();
    render();
  }
}

void Surface::render() {
  if (m_surface == nullptr || m_renderContext == nullptr || !m_renderTarget.isReady()) {
    return;
  }
  if (m_firstFrameGate && !m_firstFrameGate()) {
    return;
  }
  m_firstFrameGate = nullptr;
  if (!m_firstFrameRendered && holdFirstFrameForPendingContent()) {
    return;
  }
  m_firstFrameRendered = true;
  m_pendingContentTimer.stop();

  requestFrame();
  traceSurfaceEvent(*this, "render-begin");
  RenderFrameResult frameResult{};
  const float renderMs =
      elapsedMs([&] { frameResult = m_renderContext->renderScene(m_renderTarget, m_sceneRoot, m_overlayNode); });
  if (!frameResult.presented && m_surface != nullptr) {
    // No buffer was swapped, so commit explicitly to release the armed frame callback and any pending surface state.
    wl_surface_commit(m_surface);
  }
  traceSurfaceEvent(*this, "render-end");
  recordSurfaceProfileEvent(*this, SurfaceProfileEvent::Render, renderMs);
  logSlowSurfaceOperation(
      renderMs, "surface render took {:.1F}ms ({}x{} logical, {}x{} buffer)", renderMs, m_width, m_height,
      m_renderTarget.bufferWidth(), m_renderTarget.bufferHeight()
  );

  if (m_sceneRoot != nullptr) {
    m_sceneRoot->clearDirty();
  }
  if (m_overlayNode != nullptr) {
    m_overlayNode->clearDirty();
  }
  m_redrawRequested = frameResult.needsFollowUpFrame;
}

namespace {

  // Long enough for icon and avatar decodes to land, short enough that a slow or stuck decode never delays mapping
  // noticeably.
  constexpr auto kPendingContentHold = std::chrono::milliseconds(50);
  constexpr auto kPendingContentPoll = std::chrono::milliseconds(4);

  bool subtreeHasPendingContent(const Node* node) {
    if (node == nullptr || !node->visible()) {
      return false;
    }
    if (node->hasPendingContent()) {
      return true;
    }
    return std::ranges::any_of(node->children(), [](const auto& child) {
      return subtreeHasPendingContent(child.get());
    });
  }

} // namespace

bool Surface::holdFirstFrameForPendingContent() {
  if (!m_holdFirstFrameForPendingContent
      || (!subtreeHasPendingContent(m_sceneRoot) && !subtreeHasPendingContent(m_overlayNode))) {
    return false;
  }

  const auto now = std::chrono::steady_clock::now();
  if (!m_pendingContentDeadline.has_value()) {
    m_pendingContentDeadline = now + kPendingContentHold;
  }
  if (now >= *m_pendingContentDeadline) {
    return false;
  }
  // A held frame stays pending until the next requestRedraw(); poll until the decodes land or the deadline passes.
  if (!m_pendingContentTimer.active()) {
    m_pendingContentTimer.startRepeating(kPendingContentPoll, [this] { requestRedraw(); });
  }
  return true;
}

void Surface::requestFrame() {
  if (m_frameCallback != nullptr) {
    m_frameCallbackShouldTick = m_frameCallbackShouldTick || m_nextFrameCallbackShouldTick;
    m_nextFrameCallbackShouldTick = false;
    return;
  }

  const bool activeAnimations = m_animationManager != nullptr && m_animationManager->hasActive();
  m_frameCallbackShouldTick = m_nextFrameCallbackShouldTick || activeAnimations;
  m_nextFrameCallbackShouldTick = false;

  m_frameCallback = wl_surface_frame(m_surface);
  if (m_frameCallback != nullptr) {
    wl_callback_add_listener(m_frameCallback, &kFrameListener, this);
  }
}

void Surface::destroySurface() {
  cancelQueuedFrameWork();
  cancelQueuedRender();

  if (m_frameCallback != nullptr) {
    wl_callback_destroy(m_frameCallback);
    m_frameCallback = nullptr;
  }

  m_renderTarget.destroy();

  if (m_fractionalScale != nullptr) {
    wp_fractional_scale_v1_destroy(m_fractionalScale);
    m_fractionalScale = nullptr;
  }
  m_preferredScaleNumerator = 0;

  if (m_viewport != nullptr) {
    wp_viewport_destroy(m_viewport);
    m_viewport = nullptr;
    m_viewportSourceWidth = 0;
    m_viewportSourceHeight = 0;
  }

  if (m_surface != nullptr) {
    wl_surface_destroy(m_surface);
    m_surface = nullptr;
    m_opaque = false;
  }

  m_running = false;
  m_configured = false;
}

void Surface::preparePendingFrame() {
  if (m_prepareFrameCallback == nullptr || (!m_updateRequested && !m_layoutRequested)) {
    return;
  }
  if (!ensureRenderTargetReady()) {
    return;
  }

  UiPhaseScope preparePhase(UiPhase::PrepareFrame);
  const bool needsUpdate = m_updateRequested;
  const bool needsLayout = m_layoutRequested;
  m_updateRequested = false;
  m_layoutRequested = false;
  ScopedBoolFlag preparing{m_inPrepareFrame};
  const float callbackMs =
      elapsedMs([this, needsUpdate, needsLayout] { m_prepareFrameCallback(needsUpdate, needsLayout); });
  recordSurfaceProfileEvent(*this, SurfaceProfileEvent::PrepareCallback, callbackMs);
  logSlowSurfaceOperation(
      callbackMs, "surface prepareFrame callback took {:.1F}ms ({}, {}x{} logical)", callbackMs,
      static_cast<const void*>(this), m_width, m_height
  );
}

void Surface::kickFrameLoop() {
  if (!m_running
      || !m_configured
      || m_frameCallback != nullptr
      || m_inFrameHandler
      || m_inPrepareFrame
      || m_frameWorkQueued) {
    return;
  }

  // Anchor the animation clock at "now" instead of clearing it. On the next
  // handleFrameDone, deltaMs is computed against this anchor, so animations
  // that start while the surface was idle get a real first-tick deltaMs
  // instead of zero (which would waste the first tick at t=0).
  m_lastFrameAt = std::chrono::steady_clock::now();

  if (m_updateRequested || m_layoutRequested) {
    queueFrameWork();
    return;
  }

  queueRenderIfNeeded();
}

void Surface::queueFrameWork(bool runFrameTick, float deltaMs) {
  if (runFrameTick) {
    m_frameTickPending = true;
    m_pendingFrameDeltaMs = deltaMs;
  }
  if (m_frameWorkQueued) {
    return;
  }
  m_frameWorkQueued = true;
  recordSurfaceProfileEvent(*this, SurfaceProfileEvent::QueueFrameWork);
  pendingFrameWorkQueue().push_back(this);
}

void Surface::cancelQueuedFrameWork() {
  if (!m_frameWorkQueued) {
    return;
  }
  auto& queue = pendingFrameWorkQueue();
  std::ranges::replace(queue, this, nullptr);
  m_frameWorkQueued = false;
  m_frameTickPending = false;
  m_pendingFrameDeltaMs = 0.0F;
}

void Surface::processQueuedFrameWork() {
  m_frameWorkQueued = false;
  recordSurfaceProfileEvent(*this, SurfaceProfileEvent::ProcessFrameWork);
  if (m_surface == nullptr || !m_configured) {
    m_frameTickPending = false;
    m_pendingFrameDeltaMs = 0.0F;
    return;
  }

  const bool runFrameTick = m_frameTickPending;
  const float deltaMs = m_pendingFrameDeltaMs;
  m_frameTickPending = false;
  m_pendingFrameDeltaMs = 0.0F;

  if (runFrameTick) {
    ScopedBoolFlag frameHandler{m_inFrameHandler};

    if (m_animationManager != nullptr) {
      const float tickMs = elapsedMs([this, deltaMs] { m_animationManager->tick(deltaMs); });
      recordSurfaceProfileEvent(*this, SurfaceProfileEvent::AnimationTick, tickMs);
      logSlowSurfaceOperation(
          tickMs, "surface animation tick took {:.1F}ms ({}, {}x{} logical)", tickMs, static_cast<const void*>(this),
          m_width, m_height
      );
    }

    // Frame-tick callbacks make the surface's render target current and do GL
    // work. Skip them until the target is ready; on wlroots compositors the
    // surface can be configured a frame before its EGL surface exists.
    if (m_frameTickCallback && ensureRenderTargetReady()) {
      const float callbackMs = elapsedMs([this, deltaMs] { m_frameTickCallback(deltaMs); });
      recordSurfaceProfileEvent(*this, SurfaceProfileEvent::FrameTick, callbackMs);
      logSlowSurfaceOperation(
          callbackMs, "surface frame tick callback took {:.1F}ms ({}, {}x{} logical)", callbackMs,
          static_cast<const void*>(this), m_width, m_height
      );
    }

    if (m_updateCallback) {
      const float updateMs = elapsedMs([this] { m_updateCallback(); });
      recordSurfaceProfileEvent(*this, SurfaceProfileEvent::UpdateCallback, updateMs);
      logSlowSurfaceOperation(
          updateMs, "surface update callback took {:.1F}ms ({}, {}x{} logical)", updateMs,
          static_cast<const void*>(this), m_width, m_height
      );
    }
  }

  preparePendingFrame();
  queueRenderIfNeeded();
  // Frame loop stops here when idle. Restarted by requestRedraw().
}

void Surface::queueRenderIfNeeded() {
  const bool invalidated = m_sceneRoot != nullptr && (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty());
  const bool animating = m_animationManager != nullptr && m_animationManager->hasActive();
  if (m_redrawRequested || invalidated) {
    queueRender();
  } else if (animating) {
    continueAnimationFrameLoop();
  }
}

void Surface::continueAnimationFrameLoop() {
  if (m_surface == nullptr || m_frameCallback != nullptr) {
    return;
  }

  // A frame callback becomes active on commit. With no changed pixels, commit
  // only the callback state and retain the current buffer instead of repainting it.
  requestFrame();
  if (m_frameCallback != nullptr) {
    wl_surface_commit(m_surface);
  }
}

void Surface::queueRender() {
  if (m_renderQueued) {
    return;
  }
  m_renderQueued = true;
  recordSurfaceProfileEvent(*this, SurfaceProfileEvent::QueueRender);
  pendingRenderQueue().push_back(this);
}

void Surface::cancelQueuedRender() {
  if (!m_renderQueued) {
    return;
  }
  auto& queue = pendingRenderQueue();
  std::ranges::replace(queue, this, nullptr);
  m_renderQueued = false;
}

void Surface::renderQueuedFrame() {
  m_renderQueued = false;
  recordSurfaceProfileEvent(*this, SurfaceProfileEvent::ProcessQueuedRender);
  if (m_surface == nullptr || !m_configured) {
    return;
  }

  preparePendingFrame();
  const bool invalidated = m_sceneRoot != nullptr && (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty());
  if (m_redrawRequested || invalidated) {
    render();
  }
}

bool Surface::ensureRenderTargetReady() {
  if (m_renderContext == nullptr) {
    return true;
  }
  if (m_surface == nullptr || m_width == 0 || m_height == 0) {
    return false;
  }

  resizeRenderTarget();
  return m_renderTarget.isReady();
}

bool Surface::hasPendingRenders() { return !pendingRenderQueue().empty(); }

bool Surface::hasPendingFrameWork() { return !pendingFrameWorkQueue().empty(); }

SurfaceIdleProfileSnapshot Surface::takeIdleProfileSnapshot(bool reset) {
  SurfaceIdleProfileSnapshot snapshot;
  if (!idleProfileEnabled()) {
    return snapshot;
  }

  auto& state = surfaceProfileState();
  snapshot.total = state.total;
  snapshot.surfaces.reserve(state.surfaces.size());
  for (const auto& [surface, entry] : state.surfaces) {
    (void)surface;
    snapshot.surfaces.push_back(entry);
  }

  if (reset) {
    state = SurfaceProfileState{};
  }
  return snapshot;
}

void Surface::drainPendingFrameWork() { drainQueue(pendingFrameWorkQueue(), &Surface::processQueuedFrameWork); }

void Surface::drainPendingRenders() { drainQueue(pendingRenderQueue(), &Surface::renderQueuedFrame); }
