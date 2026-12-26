#include "idle/idle_grace_overlay.h"

#include "core/log.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <utility>

namespace {
  constexpr Logger kLog("idle-grace");
} // namespace

IdleGraceOverlay::Instance::Instance(WaylandConnection& wayland, RenderContext* renderContext)
    : dim(ui::box({.fill = fixedColorSpec(rgba(0.0F, 0.0F, 0.0F, 1.0F))})),
      surface(
          wayland,
          {.nameSpace = "pollen-idle-grace",
           .layer = LayerShellLayer::Overlay,
           .anchor =
               LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left | LayerShellAnchor::Right,
           .exclusiveZone = -1,
           .keyboard = LayerShellKeyboard::None,
           .defaultHeight = 1080}
      ) {
  surface.setClickThrough(true);
  surface.setAnimationManager(&animations);
  surface.setRenderContext(renderContext);
  surface.setSceneRoot(dim.get());
  surface.setConfigureCallback([this](std::uint32_t width, std::uint32_t height) {
    dim->setFrameSize(static_cast<float>(width), static_cast<float>(height));
  });
}

void IdleGraceOverlay::initialize(WaylandConnection& wayland, RenderContext* renderContext) {
  m_wayland = &wayland;
  m_renderContext = renderContext;
}

void IdleGraceOverlay::onOutputChange() {
  if (m_phase != Phase::Hidden) {
    // A new output joins already black; never restart the fade on surviving outputs.
    syncOutputs(std::chrono::milliseconds::zero());
  }
}

void IdleGraceOverlay::show(std::chrono::milliseconds fadeIn, std::function<void()> onFadeComplete) {
  if (holding() || m_wayland == nullptr || m_renderContext == nullptr) {
    if (onFadeComplete) {
      onFadeComplete();
    }
    return;
  }
  m_phase = Phase::Fading;
  m_onAllFadesComplete = std::move(onFadeComplete);
  syncOutputs(std::max(std::chrono::milliseconds(1), fadeIn));
}

void IdleGraceOverlay::holdOpaque() {
  if (m_phase != Phase::Fading) {
    return;
  }
  m_phase = Phase::Held;
  m_onAllFadesComplete = {};
  for (auto& [output, inst] : m_instances) {
    inst.surface.setOpaque(true);
    if (inst.fading) {
      // The fallback timer can win with a compositor frame callback still outstanding.
      inst.animations.cancelAll();
      inst.fading = false;
      inst.dim->setOpacity(1.0F);
      inst.surface.discardPendingFrameCallback();
      inst.surface.renderNow();
    }
  }
}

void IdleGraceOverlay::hide() {
  m_phase = Phase::Hidden;
  m_onAllFadesComplete = {};
  m_instances.clear();
}

void IdleGraceOverlay::syncOutputs(std::chrono::milliseconds fadeIn) {
  const auto& outputs = m_wayland->outputs();
  std::erase_if(m_instances, [&](const auto& entry) {
    return !outputs.find(entry.first) || !entry.second.surface.isRunning();
  });
  for (const auto& output : outputs) {
    if (!output.done || !output.output || !output.hasUsableGeometry()) {
      continue;
    }
    auto [it, added] = m_instances.try_emplace(output.output, *m_wayland, m_renderContext);
    if (!added) {
      continue;
    }
    auto& inst = it->second;
    if (!inst.surface.initialize(output.output)) {
      kLog.warn("idle grace: failed to initialize layer surface on {}", output.connectorName);
      m_instances.erase(it);
      continue;
    }
    if (fadeIn == std::chrono::milliseconds::zero()) {
      inst.surface.setOpaque(true);
      continue;
    }
    inst.fading = true;
    inst.dim->setOpacity(0.0F);
    inst.animations.animate(
        0.0F, 1.0F, static_cast<float>(fadeIn.count()), Easing::EaseInOutCubic,
        [&inst](float opacity) { inst.dim->setOpacity(opacity); },
        [this, &inst] {
          inst.fading = false;
          completeIfReady();
        }
    );
  }
  completeIfReady();
}

void IdleGraceOverlay::completeIfReady() {
  if (m_onAllFadesComplete
      && std::ranges::none_of(m_instances, [](const auto& entry) { return entry.second.fading; })) {
    std::exchange(m_onAllFadesComplete, {})();
  }
}
