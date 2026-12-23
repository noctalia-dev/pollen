#include "shell/notification/notification_toast.h"

#include "config/config_service.h"
#include "config/config_types.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "cursor-shape-v1-client-protocol.h"
#include "notification/notification_manager.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "render/scene/input_area.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"
#include "ui/style.h"
#include "umbriel/compositor_platform.h"
#include "util/string_utils.h"
#include "wayland/surface.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

  constexpr Logger kLog("notification");

  constexpr float kQueuedY = -1.0F;
  constexpr auto kExitFallbackGrace = std::chrono::milliseconds(50);

  std::uint32_t toastSurfaceAnchor(std::string_view position) {
    if (position.ends_with("_left")) {
      return LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Left;
    }
    if (position.ends_with("_center")) {
      return LayerShellAnchor::Top | LayerShellAnchor::Bottom;
    }
    return LayerShellAnchor::Top | LayerShellAnchor::Bottom | LayerShellAnchor::Right;
  }

  struct ToastSurfaceMargins {
    std::int32_t top = 0;
    std::int32_t right = 0;
    std::int32_t bottom = 0;
    std::int32_t left = 0;
  };

  ToastSurfaceMargins
  toastSurfaceMargins(std::string_view position, const ToastStyle& style, std::int32_t verticalMargin) {
    ToastSurfaceMargins margins{
        .top = verticalMargin,
        .right = style.sideMargin,
        .bottom = verticalMargin,
        .left = style.sideMargin,
    };
    if (position.ends_with("_center")) {
      margins.right = 0;
      margins.left = 0;
    }
    return margins;
  }

} // namespace

NotificationToast::NotificationToast(
    WaylandConnection& wayland, CompositorPlatform& platform, ConfigService& config, NotificationManager& notifications,
    RenderContext& renderContext, HttpClient& httpClient
)
    : m_wayland(wayland), m_platform(platform), m_config(config), m_notifications(notifications),
      m_renderContext(renderContext), m_icons(httpClient, [this] { requestLayout(); }),
      m_cards(
          config, m_icons,
          {
              .hoverChanged =
                  [this](uint32_t id, int durationMs, bool hovered) {
                    if (hovered) {
                      beginPopupHover(id);
                    } else {
                      endPopupHover(id, durationMs);
                    }
                  },
              .replyFocusChanged =
                  [this](uint32_t id, int durationMs, bool focused) { setReplyFocused(id, durationMs, focused); },
              .dismiss = [this](uint32_t id) { requestClose(id, CloseReason::Dismissed); },
              .invokeAction = [this](
                                  uint32_t id, const std::string& action, wl_surface* source
                              ) { invokeAction(id, action, source); },
              .submitReply = [this](
                                 uint32_t id, const std::string& text, wl_surface* source
                             ) { submitInlineReply(id, text, source); },
          }
      ) {
  m_appIconColorizeConn = shellAppIconColorizationChanged().connect([this] { requestLayout(); });
}

NotificationToast::~NotificationToast() {
  if (m_callbackToken >= 0) {
    m_notifications.removeEventCallback(m_callbackToken);
  }
  destroySurfaces();
}

void NotificationToast::initialize() {
  m_callbackToken = m_notifications.addEventCallback([this](const Notification& n, NotificationEvent event) {
    onNotificationEvent(n, event);
  });
}

void NotificationToast::onConfigReload() {
  if (m_entries.empty() && m_instances.empty()) {
    return;
  }
  ensureSurfaces();
  std::vector<bool> wasPlaced(m_entries.size(), false);
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    wasPlaced[i] = hasPlacement(m_entries[i]);
    if (!m_entries[i].exiting) {
      refreshEntryGeometry(m_entries[i]);
    }
  }

  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    if (wasPlaced[i]) {
      m_entries[i].y = kQueuedY;
    }
  }

  const bool newestOnEdge = isNewestOnEdge();
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    const std::size_t i = newestOnEdge ? m_entries.size() - 1 - n : n;
    auto& entry = m_entries[i];
    if (entry.exiting || (!newestOnEdge && !wasPlaced[i])) {
      continue;
    }
    if (const auto placement = findPlacementY(entry.height, entry.targetOutput); placement.has_value()) {
      entry.y = *placement;
      if (!wasPlaced[i]) {
        entry.remainingProgress = 1.0F;
        if (entry.content.displayDurationMs > 0) {
          m_notifications.resumeExpiry(entry.content.notificationId, entry.content.displayDurationMs);
        }
      }
    } else if (entry.content.displayDurationMs > 0) {
      m_notifications.pauseExpiry(entry.content.notificationId);
    }
  }

  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    syncEntryVisibility(i);
  }
  revealQueuedEntries();
  enforceMaxVisible();
  reflowNewestOnEdge();
  requestLayout();
}

void NotificationToast::onOutputChange() {
  if (m_entries.empty() && m_instances.empty()) {
    return;
  }
  ensureSurfaces();
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    syncEntryVisibility(i);
  }
  revealQueuedEntries();
  enforceMaxVisible();
  reflowNewestOnEdge();
  requestLayout();
}

void NotificationToast::hideDndSuppressed() {
  std::erase_if(m_pendingAdds, [](const Notification& pending) {
    return pending.dndPolicy == NotificationDndPolicy::Respect;
  });

  for (std::size_t index = m_entries.size(); index-- > 0;) {
    const auto& entry = m_entries[index];
    if (entry.dndPolicy != NotificationDndPolicy::Respect) {
      continue;
    }

    if (entry.content.displayDurationMs > 0) {
      const float remaining = std::clamp(entry.remainingProgress, 0.0F, 1.0F);
      const int32_t remainingMs = std::max<int32_t>(
          0, static_cast<int32_t>(std::ceil(static_cast<float>(entry.content.displayDurationMs) * remaining))
      );
      m_notifications.resumeExpiry(entry.content.notificationId, remainingMs);
    }

    const uint32_t notificationId = entry.content.notificationId;
    finishRemoval(notificationId);
  }
}

void NotificationToast::requestLayout() {

  for (auto& inst : m_instances) {
    if (inst->surface != nullptr) {
      inst->rebuildRequested = true;
      inst->surface->requestLayout();
    }
  }
}

void NotificationToast::requestRedraw() {
  for (auto& inst : m_instances) {
    if (inst->surface != nullptr) {
      inst->surface->requestRedraw();
    }
  }
}

// --- Notification events ---

void NotificationToast::onNotificationEvent(const Notification& n, NotificationEvent event) {
  switch (event) {
  case NotificationEvent::Added:
    if (m_notifications.doNotDisturb() && n.dndPolicy == NotificationDndPolicy::Respect) {
      break;
    }
    m_pendingAdds.push_back(n);
    schedulePendingAdds();
    break;
  case NotificationEvent::Updated:
    updatePopup(n);
    break;
  case NotificationEvent::Closed:
    std::erase_if(m_pendingAdds, [id = n.id](const Notification& pending) { return pending.id == id; });
    removePopup(n.id);
    break;
  }
}

void NotificationToast::updatePopup(const Notification& n) {
  if (const auto pending = std::ranges::find(m_pendingAdds, n.id, &Notification::id); pending != m_pendingAdds.end()) {
    *pending = n;
    return;
  }
  const auto it = std::ranges::find_if(m_entries, [&n](const PopupEntry& entry) {
    return entry.content.notificationId == n.id && !entry.exiting;
  });
  if (it == m_entries.end()) {
    return;
  }
  auto& entry = *it;
  const auto i = static_cast<std::size_t>(std::distance(m_entries.begin(), it));

  const ToastContent previous = std::exchange(entry.content, ToastContent(n));
  const float previousHeight = entry.height;
  const bool previouslyPlaced = hasPlacement(entry);
  entry.dndPolicy = n.dndPolicy;
  entry.remainingProgress = 1.0F;
  refreshEntryGeometry(entry);
  const bool showProgress = m_cards.showsProgress(entry.content);
  const bool heightChanged = std::abs(previousHeight - entry.height) > 0.5F;
  const bool layoutChanged = previous.appName != n.appName
      || previous.summary != n.summary
      || previous.body != n.body
      || previous.actions != n.actions
      || previous.icon != n.icon
      || previous.imageData != n.imageData
      || previous.preview != n.preview
      || previous.actionIcons != n.actionIcons
      || heightChanged
      || m_cards.showsProgress(previous) != showProgress;
  const bool hovered = entry.hovered;

  if (previouslyPlaced && !isNewestOnEdge() && !canKeepPlacement(entry)) {
    queueEntry(entry);
  }

  for (auto& inst : m_instances) {
    if (i >= inst->cards.size() || inst->cards[i].card.root == nullptr) {
      continue;
    }
    auto& cs = inst->cards[i];
    if (layoutChanged) {
      // If the entry reveal animation was still running when this update/replace
      // arrived (e.g. Thunar replacing its USB notification mid-reveal), the rebuilt
      // card would otherwise be frozen at the partial reveal forever, leaving it
      // permanently clipped by the viewport's clipChildren scissor.
      const float reveal = cs.card.revealed(style());
      resetPopupHover(n.id, entry.content.displayDurationMs, false);
      inst->sceneRoot->removeChild(cs.card.root);
      cs = {};
      buildCard(*inst, cs, entry);
      revealCard(*inst, cs, n.id, reveal, hasPlacement(entry) ? cardSurfaceY(*inst, i) : 0.0F);
    }

    if (cs.card.progressBar != nullptr) {
      cs.card.progressBar->setVisible(showProgress);
      cs.card.progressBar->setParticipatesInLayout(showProgress);
      if (showProgress) {
        cs.card.progressBar->setProgress(1.0F);
      }
    }
    inst->animations.cancel(std::exchange(cs.countdownAnimId, 0));
    if (entry.content.displayDurationMs >= 0 && !hovered) {
      startCountdown(*inst, cs, n.id, 1.0F, entry.content.displayDurationMs);
    }

    // Flash
    cs.card.foreground->setOpacity(0.7F);
    inst->animations.animate(
        0.7F, 1.0F, Style::animFast, Easing::EaseOutCubic,
        [foreground = cs.card.foreground](float v) { foreground->setOpacity(v); }, {}, cs.card.foreground
    );

    if (layoutChanged) {
      updateInputRegion(*inst);
      if (inst->pointerInside) {
        inst->inputDispatcher.pointerMotion(inst->lastPointerX, inst->lastPointerY, 0);
      }
    }
    inst->surface->requestRedraw();
  }
  if (hovered) {
    m_notifications.pauseExpiry(n.id);
  }

  if (!hasPlacement(entry) || heightChanged) {
    syncEntryVisibility(i);
    revealQueuedEntries();
    reflowNewestOnEdge();
  }
}

void NotificationToast::queueEntry(PopupEntry& entry) {
  entry.y = kQueuedY;
  if (entry.content.displayDurationMs > 0) {
    m_notifications.pauseExpiry(entry.content.notificationId);
  }
}

void NotificationToast::schedulePendingAdds() {
  if (m_pendingAddsScheduled) {
    return;
  }
  m_pendingAddsScheduled = true;
  DeferredCall::callLater([this] { flushPendingAdds(); });
}

void NotificationToast::flushPendingAdds() {
  m_pendingAddsScheduled = false;
  if (m_pendingAdds.empty()) {
    return;
  }
  const bool dndEnabled = m_notifications.doNotDisturb();
  auto pending = std::move(m_pendingAdds);
  m_pendingAdds.clear();
  for (const auto& n : pending) {
    if (!dndEnabled || n.dndPolicy != NotificationDndPolicy::Respect) {
      addPopup(n);
    }
  }
}

void NotificationToast::addPopup(const Notification& n) {
  for (const auto& entry : m_entries) {
    if (entry.content.notificationId == n.id) {
      return;
    }
  }

  ensureSurfaces();

  PopupEntry entry{.content = ToastContent(n)};
  entry.targetOutput = m_followFocusedOutput ? m_focusedOutput : nullptr;
  entry.dndPolicy = n.dndPolicy;
  refreshEntryGeometry(entry);
  bool placed = false;
  if (isNewestOnEdge()) {
    const float placementBottom = maxPlacementBottom(entry.targetOutput);
    const float edgeY = style().fromBottom ? placementBottom - entry.height : 0.0F;
    if (edgeY >= 0.0F && edgeY + entry.height <= placementBottom + 0.5F) {
      entry.y = edgeY;
      placed = true;
    }
  } else if (const auto placement = findPlacementY(entry.height, entry.targetOutput); placement.has_value()) {
    entry.y = *placement;
    placed = true;
  }
  if (!placed && entry.content.displayDurationMs > 0) {
    // Queued off-screen: freeze the manager-side auto-dismiss timer so the notification
    // doesn't expire silently before a slot opens up. It will be resumed with the full
    // duration when revealQueuedEntries() places the card.
    m_notifications.pauseExpiry(n.id);
  }
  m_entries.push_back(std::move(entry));
  std::size_t index = m_entries.size() - 1;

  for (auto& inst : m_instances) {
    if (inst->sceneRoot == nullptr) {
      continue;
    }
    inst->cards.resize(m_entries.size());
  }
  reflowNewestOnEdge();
  syncEntryVisibility(index);
  revealQueuedEntries();
  enforceMaxVisible();
  reflowNewestOnEdge();

  kLog.debug("notification toast: showing #{}", n.id);
}

void NotificationToast::requestClose(uint32_t notificationId, CloseReason reason) {
  if (std::ranges::contains(m_notifications.all(), notificationId, &Notification::id)) {
    m_notifications.close(notificationId, reason);
    return;
  }
  removePopup(notificationId);
}

void NotificationToast::removePopup(uint32_t notificationId) {
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    if (m_entries[i].content.notificationId == notificationId && !m_entries[i].exiting) {
      dismissPopup(i);
      return;
    }
  }
}

void NotificationToast::dismissPopup(std::size_t index) {
  if (index >= m_entries.size()) {
    return;
  }
  auto& entry = m_entries[index];
  if (entry.exiting) {
    return;
  }
  entry.exiting = true;
  entry.exitFallbackTimer.start(
      std::chrono::milliseconds(Style::animNormal) + kExitFallbackGrace,
      [this, notificationId = entry.content.notificationId] {
        if (findEntry(notificationId) != nullptr) {
          finishRemoval(notificationId);
          for (auto& inst : m_instances) {
            if (inst->surface != nullptr) {
              inst->surface->renderNow();
            }
          }
        }
      }
  );

  bool hadVisibleCard = false;
  for (auto& inst : m_instances) {
    if (index < inst->cards.size() && inst->cards[index].card.root != nullptr) {
      hadVisibleCard = true;
    }
    dismissCardFromInstance(*inst, index);
  }
  if (!hadVisibleCard) {
    finishRemoval(entry.content.notificationId);
  }
}

void NotificationToast::finishRemoval(uint32_t notificationId) {
  const auto it = std::ranges::find_if(m_entries, [notificationId](const PopupEntry& entry) {
    return entry.content.notificationId == notificationId;
  });
  if (it == m_entries.end()) {
    return;
  }
  const auto index = static_cast<std::size_t>(std::distance(m_entries.begin(), it));

  // Remove card nodes from all instances
  for (auto& inst : m_instances) {
    if (index < inst->cards.size()) {
      removeCardFromInstance(*inst, index);
      inst->cards.erase(inst->cards.begin() + static_cast<std::ptrdiff_t>(index));
    }
  }

  m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(index));

  if (m_entries.empty()) {
    destroySurfaces();
  } else {
    ensureSurfaces();
    if (m_config.config().notification.collapseOnDismiss) {
      collapseStack();
    }
    if (revealQueuedEntries()) {
      reflowNewestOnEdge();
    }
    // A placed entry can overflow a shorter monitor and stay absent there while it fits a
    // taller one. Now that this dismissal freed room (and any collapse repacked the stack),
    // re-check per-instance visibility so it appears on monitors where it now fits.
    for (std::size_t i = 0; i < m_entries.size(); ++i) {
      syncEntryVisibility(i);
    }
  }
}

// --- Per-instance card management ---

void NotificationToast::buildCard(Instance& inst, Instance::CardState& cs, const PopupEntry& entry) {
  m_renderContext.makeCurrent(inst.surface->renderTarget());
  inst.sceneRoot->addChild(m_cards.build(
      cs.card, inst.surface->renderTarget().renderer(), entry.content, inst.surface->wlSurface(),
      [surface = inst.surface.get()] { surface->requestRedraw(); }
  ));
}

void NotificationToast::revealCard(
    Instance& inst, Instance::CardState& cs, uint32_t notificationId, float from, float y
) {
  const ToastStyle current = style();
  inst.animations.cancel(std::exchange(cs.entryAnimId, 0));
  cs.card.applyReveal(current, from, y);
  if (from >= 1.0F) {
    if (auto* popup = findEntry(notificationId); popup != nullptr) {
      popup->entryRevealed = true;
    }
    return;
  }
  // Card removal can shift the cards vector during an animation. Re-look up the
  // state by notification id in completion callbacks instead of capturing it.
  cs.entryAnimId = inst.animations.animate(
      from, 1.0F, Style::animNormal, Easing::EaseOutCubic,
      [card = cs.card, current, y](float v) { card.applyReveal(current, v, y); },
      [this, &inst, notificationId] {
        if (auto* state = findCardState(inst, notificationId); state != nullptr) {
          state->entryAnimId = 0;
        }
        if (auto* popup = findEntry(notificationId); popup != nullptr) {
          popup->entryRevealed = true;
        }
      },
      cs.card.root
  );
}

// Every instance that hosts a card runs its own countdown and requests the close when it finishes;
// closing twice is harmless. Picking a single "driver" instance is unsafe because addCardToInstance
// skips instances whose surface can't fit the card, so the nominal driver may never have a card at all.
void NotificationToast::startCountdown(
    Instance& inst, Instance::CardState& cs, uint32_t notificationId, float from, int durationMs
) {
  ProgressBar* const progressBar = cs.card.progressBar;
  const void* owner =
      progressBar != nullptr ? static_cast<const void*>(progressBar) : static_cast<const void*>(cs.card.foreground);
  inst.animations.cancel(cs.countdownAnimId);
  cs.countdownAnimId = inst.animations.animateTimer(
      from, 0.0F, static_cast<float>(durationMs) * from, Easing::Linear,
      [this, progressBar, notificationId](float v) {
        if (progressBar != nullptr) {
          progressBar->setProgress(v);
        }
        if (auto* popup = findEntry(notificationId); popup != nullptr) {
          popup->remainingProgress = v;
        }
      },
      [this, notificationId] {
        DeferredCall::callLater([this, notificationId] { requestClose(notificationId, CloseReason::Expired); });
      },
      owner
  );
}

void NotificationToast::addCardToInstance(Instance& inst, std::size_t entryIndex, bool fromSceneRebuild) {
  auto& entry = m_entries[entryIndex];
  if (!entryTargetsOutput(entry, inst.output)
      || !hasPlacement(entry)
      || !fitsOnSurface(entry, static_cast<float>(inst.surface->height()))) {
    return;
  }

  if (entryIndex >= inst.cards.size()) {
    inst.cards.resize(entryIndex + 1);
  }

  auto& cs = inst.cards[entryIndex];
  cs = {};
  buildCard(inst, cs, entry);

  // Skip entry motion on scene rebuild once the toast has already revealed.
  const uint32_t notificationId = entry.content.notificationId;
  const bool playEntryAnimation = !fromSceneRebuild || !entry.entryRevealed;
  revealCard(inst, cs, notificationId, playEntryAnimation ? 0.0F : 1.0F, cardSurfaceY(inst, entryIndex));

  // A persistent toast keeps a full bar and never closes on its own.
  const int durationMs = entry.content.displayDurationMs;
  const float progress = durationMs < 0 ? 1.0F : std::clamp(entry.remainingProgress, 0.0F, 1.0F);
  if (cs.card.progressBar != nullptr) {
    cs.card.progressBar->setProgress(progress);
  }
  if (durationMs >= 0 && !entry.replyInputFocused && !entry.hovered) {
    startCountdown(inst, cs, notificationId, progress, durationMs);
  }

  InputArea* const root = cs.card.root;
  const bool hasDefaultAction = entry.content.hasAction("default");
  root->setOnEnter([this, notificationId, durationMs, root, hasDefaultAction](const InputArea::PointerData&) {
    root->setCursorShape(
        hasDefaultAction ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT
    );
    beginPopupHover(notificationId);
  });
  root->setOnLeave([this, notificationId, durationMs, root] {
    root->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    endPopupHover(notificationId, durationMs);
  });

  updateInputRegion(inst);
  if (inst.pointerInside) {
    inst.inputDispatcher.pointerMotion(inst.lastPointerX, inst.lastPointerY, 0);
  }
  inst.surface->requestRedraw();
}

void NotificationToast::cancelCardAnimations(Instance& inst, Instance::CardState& cs) {
  for (auto* id : {&cs.countdownAnimId, &cs.entryAnimId, &cs.slideAnimId, &cs.exitAnimId}) {
    inst.animations.cancel(std::exchange(*id, 0));
  }
}

void NotificationToast::removeCardFromInstance(Instance& inst, std::size_t entryIndex) {
  if (entryIndex >= inst.cards.size()) {
    return;
  }

  auto& cs = inst.cards[entryIndex];
  cancelCardAnimations(inst, cs);
  if (cs.card.root == nullptr) {
    return;
  }

  if (entryIndex < m_entries.size() && (m_entries[entryIndex].hovered || m_entries[entryIndex].hoverOwners > 0)) {
    resetPopupHover(
        m_entries[entryIndex].content.notificationId, m_entries[entryIndex].content.displayDurationMs, false
    );
  }

  if (inputAreaBelongsToCard(cs, inst.inputDispatcher.focusedArea())) {
    inst.inputDispatcher.setFocus(nullptr);
  }

  if (inst.sceneRoot != nullptr) {
    inst.sceneRoot->removeChild(cs.card.root);
  }
  cs = {};

  updateInputRegion(inst);
  syncKeyboardInteractivity(inst);
  if (inst.pointerInside) {
    inst.inputDispatcher.pointerMotion(inst.lastPointerX, inst.lastPointerY, 0);
  }

  if (inst.surface != nullptr) {
    inst.surface->requestRedraw();
  }
}

void NotificationToast::finishExitingEntryIfOrphaned(uint32_t notificationId) {
  const auto it = std::ranges::find_if(m_entries, [notificationId](const PopupEntry& entry) {
    return entry.content.notificationId == notificationId && entry.exiting;
  });
  if (it == m_entries.end()) {
    return;
  }

  const auto index = static_cast<std::size_t>(std::distance(m_entries.begin(), it));
  for (const auto& inst : m_instances) {
    if (index < inst->cards.size() && inst->cards[index].card.root != nullptr) {
      return;
    }
  }

  finishRemoval(notificationId);
}

void NotificationToast::syncEntryVisibility(std::size_t entryIndex) {
  if (entryIndex >= m_entries.size()) {
    return;
  }
  if (m_entries[entryIndex].exiting) {
    return;
  }

  for (auto& inst : m_instances) {
    if (inst->sceneRoot == nullptr || inst->surface == nullptr) {
      continue;
    }
    if (entryIndex >= inst->cards.size()) {
      inst->cards.resize(m_entries.size());
    }

    auto& cs = inst->cards[entryIndex];
    const bool shouldShow = entryTargetsOutput(m_entries[entryIndex], inst->output)
        && hasPlacement(m_entries[entryIndex])
        && fitsOnSurface(m_entries[entryIndex], static_cast<float>(inst->surface->height()));
    if (shouldShow) {
      if (cs.card.root == nullptr) {
        addCardToInstance(*inst, entryIndex);
      }
    } else if (cs.card.root != nullptr) {
      removeCardFromInstance(*inst, entryIndex);
    }
  }
}

void NotificationToast::dismissCardFromInstance(Instance& inst, std::size_t entryIndex) {
  if (entryIndex >= inst.cards.size()) {
    return;
  }

  auto& cs = inst.cards[entryIndex];
  cancelCardAnimations(inst, cs);
  if (cs.card.root == nullptr) {
    return;
  }

  const ToastStyle current = style();
  const uint32_t notificationId = m_entries[entryIndex].content.notificationId;
  cs.exitAnimId = inst.animations.animate(
      cs.card.revealed(current), 0.0F, Style::animNormal, Easing::EaseInOutQuad,
      [card = cs.card, current, y = cs.card.root->y()](float v) { card.applyReveal(current, v, y); },
      [this, &inst, notificationId] {
        if (auto* state = findCardState(inst, notificationId); state != nullptr) {
          state->exitAnimId = 0;
        }
        DeferredCall::callLater([this, notificationId] { finishRemoval(notificationId); });
      },
      cs.card.root
  );

  updateInputRegion(inst);
  inst.surface->requestRedraw();
}

NotificationToast::PopupEntry* NotificationToast::findEntry(uint32_t notificationId) {
  const auto it = std::ranges::find_if(m_entries, [notificationId](const PopupEntry& entry) {
    return entry.content.notificationId == notificationId;
  });
  if (it == m_entries.end()) {
    return nullptr;
  }
  return &*it;
}

NotificationToast::Instance::CardState* NotificationToast::findCardState(Instance& inst, uint32_t notificationId) {
  for (std::size_t i = 0; i < inst.cards.size() && i < m_entries.size(); ++i) {
    if (m_entries[i].content.notificationId == notificationId) {
      return &inst.cards[i];
    }
  }
  return nullptr;
}

void NotificationToast::beginPopupHover(uint32_t notificationId) {
  auto* popup = findEntry(notificationId);
  if (popup == nullptr) {
    return;
  }

  popup->hoverResetPending = false;
  popup->hoverResetToken += 1;
  popup->hoverOwners += 1;
  if (popup->hoverOwners == 1 && !popup->hovered) {
    popup->hovered = true;
    pauseTimeout(notificationId);
  }
}

void NotificationToast::endPopupHover(uint32_t notificationId, int totalDuration) {
  auto* popup = findEntry(notificationId);
  if (popup == nullptr) {
    return;
  }

  popup->hoverOwners = std::max(0, popup->hoverOwners - 1);
  if (popup->hoverOwners > 0) {
    return;
  }

  popup->hoverResetPending = true;
  const std::uint64_t resetToken = ++popup->hoverResetToken;
  DeferredCall::callLater([this, notificationId, totalDuration, resetToken] {
    auto* deferredPopup = findEntry(notificationId);
    if (deferredPopup == nullptr) {
      return;
    }
    if (!deferredPopup->hoverResetPending
        || deferredPopup->hoverResetToken != resetToken
        || deferredPopup->hoverOwners > 0) {
      return;
    }
    resetPopupHover(notificationId, totalDuration, true);
  });
}

void NotificationToast::resetPopupHover(uint32_t notificationId, int totalDuration, bool resumeTimer) {
  auto* popup = findEntry(notificationId);
  if (popup == nullptr) {
    return;
  }

  popup->hoverOwners = 0;
  popup->hoverResetPending = false;
  popup->hoverResetToken += 1;
  popup->hovered = false;
  if (resumeTimer) {
    resumeTimeout(notificationId, totalDuration);
  }
  if (m_config.config().notification.collapseOnDismiss) {
    collapseStack();
  }
  if (revealQueuedEntries()) {
    reflowNewestOnEdge();
  }
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    syncEntryVisibility(i);
  }
}

void NotificationToast::resetInstanceHover(Instance& inst, bool resumeTimers) {
  for (std::size_t i = 0; i < inst.cards.size() && i < m_entries.size(); ++i) {
    if (inst.cards[i].card.root == nullptr) {
      continue;
    }
    if (!m_entries[i].hovered && m_entries[i].hoverOwners == 0) {
      continue;
    }
    resetPopupHover(m_entries[i].content.notificationId, m_entries[i].content.displayDurationMs, resumeTimers);
  }
}

void NotificationToast::pauseTimeout(uint32_t notificationId) {
  pauseCountdowns(notificationId);
  m_notifications.pauseExpiry(notificationId);
}

void NotificationToast::resumeTimeout(uint32_t notificationId, int totalDuration) {
  if (totalDuration < 0) {
    return;
  }
  const auto* popup = findEntry(notificationId);
  if (popup == nullptr || popup->hovered || popup->replyInputFocused) {
    return;
  }
  const float remaining = std::clamp(popup->remainingProgress, 0.0F, 1.0F);
  if (remaining <= 0.0F) {
    m_notifications.resumeExpiry(notificationId, 0);
    return;
  }
  const int32_t remainingMs =
      std::max<int32_t>(1, static_cast<int32_t>(std::ceil(static_cast<float>(totalDuration) * remaining)));
  m_notifications.resumeExpiry(notificationId, remainingMs);
  resumeCountdowns(notificationId);
}

void NotificationToast::pauseCountdowns(uint32_t notificationId) {
  auto* entry = findEntry(notificationId);
  float remaining = (entry != nullptr) ? std::clamp(entry->remainingProgress, 0.0F, 1.0F) : 1.0F;

  for (auto& inst : m_instances) {
    auto* state = findCardState(*inst, notificationId);
    if (state == nullptr) {
      continue;
    }
    if (state->card.progressBar != nullptr) {
      remaining = std::clamp(state->card.progressBar->progress(), 0.0F, 1.0F);
    }
    if (state->countdownAnimId == 0) {
      continue;
    }
    inst->animations.cancel(state->countdownAnimId);
    state->countdownAnimId = 0;
  }

  if (entry != nullptr) {
    entry->remainingProgress = remaining;
  }
}

void NotificationToast::resumeCountdowns(uint32_t notificationId) {
  auto* entry = findEntry(notificationId);
  if (entry == nullptr || entry->content.displayDurationMs < 0 || entry->hovered || entry->replyInputFocused) {
    return;
  }

  const float remaining = std::clamp(entry->remainingProgress, 0.0F, 1.0F);
  if (remaining <= 0.0F) {
    return;
  }

  for (auto& inst : m_instances) {
    auto* state = findCardState(*inst, notificationId);
    if (state == nullptr || state->card.root == nullptr) {
      continue;
    }
    if (state->card.progressBar != nullptr) {
      state->card.progressBar->setProgress(remaining);
    }
    startCountdown(*inst, *state, notificationId, remaining, entry->content.displayDurationMs);
    inst->surface->requestRedraw();
  }
}

bool NotificationToast::revealQueuedEntries() {
  // enforceMaxVisible() only runs on add, config reload and output change; other reveal paths must respect
  // max_visible here.
  const int max = m_config.config().notification.maxVisible;
  const auto stackIsFull = [this, max](const PopupEntry& entry) {
    if (max <= 0) {
      return false;
    }
    const auto placedInStack = std::ranges::count_if(m_entries, [this, &entry](const PopupEntry& other) {
      return hasPlacement(other) && entriesShareStack(entry, other);
    });
    return placedInStack >= max;
  };
  bool revealed = false;
  bool placed = false;
  do {
    placed = false;
    for (std::size_t i = 0; i < m_entries.size(); ++i) {
      auto& entry = m_entries[i];
      if (entry.exiting || hasPlacement(entry) || stackIsFull(entry)) {
        continue;
      }
      const auto placement = findPlacementY(entry.height, entry.targetOutput);
      if (!placement.has_value()) {
        continue;
      }
      entry.y = *placement;
      revealed = true;
      // Restart the countdown and the manager-side expiry with the full duration now that
      // the card is actually visible, so the progress bar and manager timer still finish
      // together instead of the bar dismissing the toast early.
      entry.remainingProgress = 1.0F;
      if (entry.content.displayDurationMs > 0) {
        m_notifications.resumeExpiry(entry.content.notificationId, entry.content.displayDurationMs);
      }
      syncEntryVisibility(i);
      placed = true;
    }
  } while (placed);
  return revealed;
}

void NotificationToast::enforceMaxVisible() {
  const int max = m_config.config().notification.maxVisible;
  if (max <= 0) {
    return;
  }

  std::vector<std::vector<std::size_t>> placedGroups;
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    if (!hasPlacement(m_entries[i])) {
      continue;
    }
    auto group = std::ranges::find_if(placedGroups, [this, i](const auto& indices) {
      return !indices.empty() && entriesShareStack(m_entries[indices.front()], m_entries[i]);
    });
    if (group == placedGroups.end()) {
      placedGroups.push_back({i});
    } else {
      group->push_back(i);
    }
  }

  bool evicted = false;
  for (const auto& placedIndices : placedGroups) {
    if (static_cast<int>(placedIndices.size()) <= max) {
      continue;
    }
    const std::size_t evictCount = placedIndices.size() - static_cast<std::size_t>(max);
    for (std::size_t j = 0; j < evictCount; ++j) {
      const std::size_t i = placedIndices[j];
      queueEntry(m_entries[i]);
      syncEntryVisibility(i);
      evicted = true;
    }
  }

  // Close the slots left by evicted toasts, as a dismissal would, so new toasts stack after the rest.
  if (evicted && m_config.config().notification.collapseOnDismiss) {
    collapseStack();
    // The repacked stack may now fit on shorter monitors where some cards were skipped.
    for (std::size_t i = 0; i < m_entries.size(); ++i) {
      syncEntryVisibility(i);
    }
  }
}

ToastStyle NotificationToast::style() const { return ToastStyle(m_config.config()); }

bool NotificationToast::hasPlacement(const PopupEntry& entry) const { return !entry.exiting && entry.y >= 0.0F; }

bool NotificationToast::canKeepPlacement(const PopupEntry& entry) const {
  if (!hasPlacement(entry) || entry.y + entry.height > maxPlacementBottom(entry.targetOutput) + 0.5F) {
    return false;
  }

  const float top = entry.y;
  const float bottom = entry.y + entry.height;
  const float layoutGap = style().gap;
  for (const auto& other : m_entries) {
    if (!hasPlacement(other) || !entriesShareStack(entry, other)) {
      continue;
    }
    if (other.content.notificationId == entry.content.notificationId) {
      continue;
    }

    const float otherTop = other.y;
    const float otherBottom = other.y + other.height;
    const bool separated = (bottom + layoutGap <= otherTop + 0.5F) || (otherBottom + layoutGap <= top + 0.5F);
    if (!separated) {
      return false;
    }
  }

  return true;
}

bool NotificationToast::fitsOnSurface(const PopupEntry& entry, float surfaceHeight) const {
  if (!hasPlacement(entry)) {
    return false;
  }
  if (surfaceHeight <= 0.5F) {
    return false;
  }
  if (style().fromBottom) {
    // Placement Y is stored in the tallest monitor's coordinate space; map from the
    // bottom edge so shorter outputs still host the same stack.
    return entryOffsetFromPlacementBottom(entry) <= style().layoutBottom(surfaceHeight) + 0.5F;
  }
  return entry.y + entry.height <= style().layoutBottom(surfaceHeight) + 0.5F;
}
bool NotificationToast::shouldRenderOnOutput(const WaylandOutput& output) const {
  if (m_followFocusedOutput) {
    return output.output == m_focusedOutput || std::ranges::any_of(m_entries, [&output](const PopupEntry& entry) {
             return entry.targetOutput == output.output;
           });
  }
  const auto& selectedMonitors = m_config.config().notification.monitors;
  if (selectedMonitors.empty()) {
    return true;
  }
  return std::ranges::any_of(selectedMonitors, [&output](const std::string& match) {
    return outputMatchesSelector(match, output);
  });
}

bool NotificationToast::entryTargetsOutput(const PopupEntry& entry, wl_output* output) const {
  return !m_followFocusedOutput || entry.targetOutput == output;
}

bool NotificationToast::entriesShareStack(const PopupEntry& lhs, const PopupEntry& rhs) const {
  return !m_followFocusedOutput || lhs.targetOutput == rhs.targetOutput;
}

bool NotificationToast::isNewestOnEdge() const { return m_config.config().notification.newestOnEdge; }

float NotificationToast::notificationScale() const {
  for (const auto& inst : m_instances) {
    if (inst != nullptr && inst->output != nullptr) {
      if (const WaylandOutput* output = m_wayland.findOutputByWl(inst->output); output != nullptr) {
        return output->configuredScale();
      }
    }
  }
  return 1.0F;
}

void NotificationToast::refreshEntryGeometry(PopupEntry& entry) const {
  ScaledRenderer measureRenderer(m_renderContext, notificationScale());
  entry.height = m_cards.measure(measureRenderer, entry.content);
}

float NotificationToast::entryOffsetFromPlacementBottom(const PopupEntry& entry) const {
  return maxPlacementBottom(entry.targetOutput) - entry.y;
}

float NotificationToast::cardSurfaceY(const Instance& inst, std::size_t entryIndex) const {
  if (entryIndex >= m_entries.size() || inst.surface == nullptr) {
    return 0.0F;
  }
  const float layoutGap = style().gap;
  const bool bottom = style().fromBottom;
  const auto surfaceHeight = static_cast<float>(inst.surface->height());
  const float layoutBottom = style().layoutBottom(surfaceHeight);
  const float placementBottom = maxPlacementBottom(m_entries[entryIndex].targetOutput);

  // Collect this instance's present cards in from-the-edge stacking order. The "primary"
  // coordinate is the distance along the stacking direction from the anchored edge,
  // matching collapseStack(): for bottom stacking it is measured from the placement bottom.
  struct Item {
    std::size_t index;
    float primary;
    float sharedHeight;
  };
  std::vector<Item> items;
  items.reserve(m_entries.size());
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    const auto& entry = m_entries[i];
    if (!hasPlacement(entry)) {
      continue;
    }
    if (i >= inst.cards.size() || inst.cards[i].card.root == nullptr) {
      continue;
    }
    const float primary = bottom ? (placementBottom - (entry.y + entry.height)) : entry.y;
    items.push_back({i, primary, entry.height});
  }
  if (items.empty()) {
    return bottom ? layoutBottom : 0.0F;
  }
  std::ranges::sort(items, {}, &Item::primary);

  float cursor = items.front().primary;
  for (std::size_t k = 0; k < items.size(); ++k) {
    const float realHeight = inst.cards[items[k].index].card.height;
    if (items[k].index == entryIndex) {
      return bottom ? (layoutBottom - cursor - realHeight) : cursor;
    }
    // Preserve the gap the shared skeleton placed after this card (kGap normally, larger
    // when hover or a dismissed-but-not-collapsed slot left extra space), but advance by
    // the real height so the next card sits exactly below/above the previous one.
    float gapAfter = layoutGap;
    if (k + 1 < items.size()) {
      gapAfter = std::max(layoutGap, items[k + 1].primary - (items[k].primary + items[k].sharedHeight));
    }
    cursor += realHeight + gapAfter;
  }
  return bottom ? (layoutBottom - cursor) : cursor;
}

float NotificationToast::maxPlacementBottom(wl_output* targetOutput) const {
  float maxSurfaceHeight = 0.0F;
  bool haveSurfaceHeight = false;
  for (const auto& inst : m_instances) {
    if (inst != nullptr
        && inst->surface != nullptr
        && inst->surface->height() > 0
        && (targetOutput == nullptr || inst->output == targetOutput)) {
      haveSurfaceHeight = true;
      maxSurfaceHeight = std::max(maxSurfaceHeight, static_cast<float>(inst->surface->height()));
    }
  }
  if (!haveSurfaceHeight) {
    for (const auto& output : m_wayland.outputs()) {
      if (!output.done || output.output == nullptr || !output.hasUsableGeometry()) {
        continue;
      }
      if (!shouldRenderOnOutput(output)) {
        continue;
      }
      if (targetOutput != nullptr && output.output != targetOutput) {
        continue;
      }
      haveSurfaceHeight = true;
      maxSurfaceHeight = std::max(maxSurfaceHeight, static_cast<float>(surfaceHeightForOutput(output.output)));
    }
  }
  if (!haveSurfaceHeight) {
    maxSurfaceHeight = static_cast<float>(style().fallbackSurfaceHeight());
  }
  return style().layoutBottom(maxSurfaceHeight);
}

void NotificationToast::alignBottomStackToPlacementBottom(wl_output* targetOutput) {
  if (!style().fromBottom) {
    return;
  }

  bool havePlacedEntry = false;
  float stackBottom = 0.0F;
  for (const auto& entry : m_entries) {
    if (!hasPlacement(entry) || (m_followFocusedOutput && entry.targetOutput != targetOutput)) {
      continue;
    }
    const float entryBottom = entry.y + entry.height;
    if (!havePlacedEntry || entryBottom > stackBottom) {
      havePlacedEntry = true;
      stackBottom = entryBottom;
    }
  }
  if (!havePlacedEntry) {
    return;
  }

  const float delta = maxPlacementBottom(targetOutput) - stackBottom;
  if (std::abs(delta) <= 0.5F) {
    return;
  }

  for (auto& entry : m_entries) {
    if (!hasPlacement(entry) || (m_followFocusedOutput && entry.targetOutput != targetOutput)) {
      continue;
    }
    entry.y += delta;
    if (entry.y < -0.5F) {
      queueEntry(entry);
    }
  }
}

void NotificationToast::collapseStack() {
  const float layoutGap = style().gap;
  const auto collapseOutput = [this, layoutGap](wl_output* targetOutput) {
    const float placementBottom = maxPlacementBottom(targetOutput);

    struct PlacedEntry {
      std::size_t index;
      float oldPrimary;
      float newPrimary;
      bool pinned;
    };
    std::vector<PlacedEntry> placed;
    for (std::size_t i = 0; i < m_entries.size(); ++i) {
      if (hasPlacement(m_entries[i])
          && !m_entries[i].exiting
          && (!m_followFocusedOutput || m_entries[i].targetOutput == targetOutput)) {
        const float oldPrimary =
            style().fromBottom ? placementBottom - (m_entries[i].y + m_entries[i].height) : m_entries[i].y;
        placed.push_back({i, oldPrimary, oldPrimary, m_entries[i].hovered || m_entries[i].replyInputFocused});
      }
    }
    if (placed.empty()) {
      return;
    }

    float cursor = 0.0F;
    if (isNewestOnEdge()) {
      std::ranges::sort(placed, std::ranges::greater{}, &PlacedEntry::index);

      struct ReservedSlot {
        float start;
        float end;
      };
      std::vector<ReservedSlot> reserved;
      for (const auto& p : placed) {
        if (p.pinned) {
          reserved.push_back({p.oldPrimary, p.oldPrimary + m_entries[p.index].height});
        }
      }
      for (auto& p : placed) {
        const float height = m_entries[p.index].height;
        if (p.pinned) {
          p.newPrimary = p.oldPrimary;
          continue;
        }

        bool shifted = true;
        while (shifted) {
          shifted = false;
          for (const auto& slot : reserved) {
            if (cursor < slot.end + layoutGap && cursor + height + layoutGap > slot.start) {
              cursor = slot.end + layoutGap;
              shifted = true;
            }
          }
        }

        p.newPrimary = cursor;
        cursor = cursor + height + layoutGap;
      }
    } else {
      std::ranges::sort(placed, {}, &PlacedEntry::oldPrimary);
      for (auto& p : placed) {
        if (p.pinned) {
          cursor = std::max(cursor, p.oldPrimary + m_entries[p.index].height + layoutGap);
          continue;
        }

        p.newPrimary = cursor;
        cursor = cursor + m_entries[p.index].height + layoutGap;
      }
    }

    for (auto& p : placed) {
      if (style().fromBottom) {
        m_entries[p.index].y = placementBottom - p.newPrimary - m_entries[p.index].height;
      } else {
        m_entries[p.index].y = p.newPrimary;
      }
    }

    if (isNewestOnEdge()) {
      for (auto& p : placed) {
        const float height = m_entries[p.index].height;
        if (p.pinned || p.newPrimary + height <= placementBottom + 0.5F) {
          continue;
        }
        queueEntry(m_entries[p.index]);
        syncEntryVisibility(p.index);
      }
    }

    for (auto& p : placed) {
      if (!hasPlacement(m_entries[p.index])) {
        continue;
      }
      const float newY = m_entries[p.index].y;
      const float oldY = style().fromBottom ? placementBottom - p.oldPrimary - m_entries[p.index].height : p.oldPrimary;
      if (std::abs(newY - oldY) < 0.5F) {
        continue;
      }

      for (auto& inst : m_instances) {
        if (p.index >= inst->cards.size()) {
          continue;
        }
        auto& cs = inst->cards[p.index];
        if (cs.card.root == nullptr) {
          continue;
        }

        if (cs.slideAnimId != 0) {
          inst->animations.cancel(cs.slideAnimId);
          cs.slideAnimId = 0;
        }

        const float newSurfY = cardSurfaceY(*inst, p.index);

        Instance* instPtr = inst.get();
        const uint32_t entryId = m_entries[p.index].content.notificationId;

        if (cs.entryAnimId != 0) {
          revealCard(*inst, cs, entryId, cs.card.revealed(style()), newSurfY);
          continue;
        }

        const float px = style().sidePadding;
        const float oldSurfY = cs.card.root->y();
        Node* cardNode = cs.card.root;

        cs.slideAnimId = inst->animations.animate(
            oldSurfY, newSurfY, Style::animNormal, Easing::EaseInOutQuad,
            [cardNode, px](float v) { cardNode->setPosition(px, v); },
            [this, instPtr, entryId] {
              if (auto* state = findCardState(*instPtr, entryId); state != nullptr) {
                state->slideAnimId = 0;
              }
            },
            cardNode
        );
      }
    }
  };

  if (!m_followFocusedOutput) {
    collapseOutput(nullptr);
    return;
  }

  std::vector<wl_output*> targetOutputs;
  for (const auto& entry : m_entries) {
    if (std::ranges::find(targetOutputs, entry.targetOutput) == targetOutputs.end()) {
      targetOutputs.push_back(entry.targetOutput);
    }
  }
  for (wl_output* targetOutput : targetOutputs) {
    collapseOutput(targetOutput);
  }
}

void NotificationToast::reflowNewestOnEdge() {
  if (!isNewestOnEdge()) {
    return;
  }
  collapseStack();
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    syncEntryVisibility(i);
  }
}

std::optional<float> NotificationToast::findPlacementY(float candidateHeight, wl_output* targetOutput) const {
  struct Interval {
    float top = 0.0F;
    float bottom = 0.0F;
  };

  std::vector<Interval> occupied;
  occupied.reserve(m_entries.size());
  for (const auto& entry : m_entries) {
    if (!hasPlacement(entry) || (m_followFocusedOutput && entry.targetOutput != targetOutput)) {
      continue;
    }
    occupied.push_back({entry.y, entry.y + entry.height});
  }
  const float bottom = maxPlacementBottom(targetOutput);
  const float layoutGap = style().gap;
  if (style().fromBottom) {
    std::ranges::sort(occupied, std::ranges::greater{}, &Interval::bottom);
    float cursorBottom = bottom;
    for (const auto& interval : occupied) {
      const float candidateTop = cursorBottom - candidateHeight;
      if (candidateTop >= interval.bottom + layoutGap - 0.5F) {
        return candidateTop;
      }
      cursorBottom = std::min(cursorBottom, interval.top - layoutGap);
    }
    const float candidateTop = cursorBottom - candidateHeight;
    if (candidateTop >= -0.5F) {
      return candidateTop;
    }
    return std::nullopt;
  }

  std::ranges::sort(occupied, {}, &Interval::top);
  float cursor = 0.0F;
  for (const auto& interval : occupied) {
    if (cursor + candidateHeight <= interval.top - layoutGap + 0.5F) {
      return cursor;
    }
    cursor = std::max(cursor, interval.bottom + layoutGap);
  }

  if (cursor + candidateHeight <= bottom + 0.5F) {
    return cursor;
  }
  return std::nullopt;
}

uint32_t NotificationToast::surfaceHeightForOutput(wl_output* output) const {
  if (output != nullptr) {
    if (const auto* wlOutput = m_wayland.findOutputByWl(output); wlOutput != nullptr) {
      const std::int32_t logicalHeight = wlOutput->effectiveLogicalHeight();
      if (logicalHeight > 0) {
        const auto offsetY = static_cast<std::int32_t>(std::max(0, m_config.config().notification.offsetY));
        const std::int32_t available = logicalHeight - (offsetY * 2);
        return static_cast<uint32_t>(std::max(1, available));
      }
    }
  }

  return style().fallbackSurfaceHeight();
}

// --- Surface lifecycle ---

void NotificationToast::ensureSurfaces() {
  const auto& notification = m_config.config().notification;
  const ToastStyle current = style();
  const std::string position(toastPosition(notification));
  const bool wasFollowingFocusedOutput = m_followFocusedOutput;
  m_followFocusedOutput = m_config.config().notification.followFocusedOutput;
  m_focusedOutput = m_followFocusedOutput ? m_platform.preferredInteractiveOutput() : nullptr;
  const auto outputIsUsable = [this](wl_output* output) {
    const WaylandOutput* waylandOutput = output != nullptr ? m_wayland.findOutputByWl(output) : nullptr;
    return waylandOutput != nullptr && waylandOutput->done && waylandOutput->hasUsableGeometry();
  };
  if (m_followFocusedOutput != wasFollowingFocusedOutput) {
    for (auto& entry : m_entries) {
      entry.targetOutput = m_followFocusedOutput ? m_focusedOutput : nullptr;
    }
  } else if (m_followFocusedOutput) {
    for (auto& entry : m_entries) {
      if (outputIsUsable(entry.targetOutput)) {
        continue;
      }
      entry.targetOutput = m_focusedOutput;
      if (hasPlacement(entry)) {
        queueEntry(entry);
      }
    }
  }
  const auto selectedMonitors = m_followFocusedOutput ? std::vector<std::string>{} : notification.monitors;
  const std::uint32_t surfaceWidth = current.surfaceWidth();
  const std::uint32_t anchor = toastSurfaceAnchor(position);
  const ToastSurfaceMargins margins = toastSurfaceMargins(position, current, std::max(0, notification.offsetY));
  if (!m_instances.empty() && (position != m_lastPosition || selectedMonitors != m_lastMonitorSelectors)) {
    for (auto& inst : m_instances) {
      if (inst->surface != nullptr) {
        TooltipManager::instance().forceDestroyForParent(inst->surface->layerSurface());
      }
      inst->animations.cancelAll();
      inst->inputDispatcher.setSceneRoot(nullptr);
    }
    m_instances.clear();
  }
  m_lastPosition = position;
  m_lastMonitorSelectors = selectedMonitors;

  // Monitor selection is a filter, not a binding: if none of the configured monitors are
  // currently connected (e.g. an external display was undocked), fall back to every available
  // output so notifications never silently disappear. Targeting is restored automatically when a
  // configured monitor reconnects via onOutputChange().
  const bool anyConfiguredPresent =
      selectedMonitors.empty()
      || std::any_of(m_wayland.outputs().begin(), m_wayland.outputs().end(), [this](const WaylandOutput& o) {
           return o.done && o.output != nullptr && o.hasUsableGeometry() && shouldRenderOnOutput(o);
         });

  const auto staleInstance = [this, anyConfiguredPresent](const auto& inst) {
    if (inst == nullptr || inst->output == nullptr) {
      return true;
    }
    const auto* output = m_wayland.findOutputByWl(inst->output);
    if (output == nullptr || !output->done || !output->hasUsableGeometry()) {
      return true;
    }
    return anyConfiguredPresent && !shouldRenderOnOutput(*output);
  };
  for (const auto& inst : m_instances) {
    if (staleInstance(inst) && inst != nullptr && inst->surface != nullptr) {
      // A tooltip popup must go before its parent layer surface.
      TooltipManager::instance().forceDestroyForParent(inst->surface->layerSurface());
    }
  }
  std::erase_if(m_instances, staleInstance);

  for (const auto& output : m_wayland.outputs()) {
    if (!output.done || output.output == nullptr || !output.hasUsableGeometry()) {
      continue;
    }
    if (anyConfiguredPresent && !shouldRenderOnOutput(output)) {
      continue;
    }

    auto existingIt = std::ranges::find_if(m_instances, [&output](const auto& inst) {
      return inst != nullptr && inst->output == output.output;
    });
    if (existingIt != m_instances.end()) {
      auto& inst = *existingIt;
      if (inst->surface != nullptr) {
        if (inst->surface->marginTop() != margins.top
            || inst->surface->marginRight() != margins.right
            || inst->surface->marginBottom() != margins.bottom
            || inst->surface->marginLeft() != margins.left) {
          inst->surface->setMargins(margins.top, margins.right, margins.bottom, margins.left);
        }
        if (inst->surface->width() != surfaceWidth) {
          // Height 0 is only valid with top+bottom anchors; preserve current height otherwise.
          inst->surface->requestSize(surfaceWidth, 0);
        }
      }
      continue;
    }

    auto inst = std::make_unique<Instance>();
    inst->output = output.output;

    auto surfaceConfig = LayerSurfaceConfig{
        .nameSpace = "pollen-notification",
        .layer = LayerShellLayer::Overlay,
        .anchor = anchor,
        .width = surfaceWidth,
        .height = 0,
        .exclusiveZone = 0,
        .marginTop = margins.top,
        .marginRight = margins.right,
        .marginBottom = margins.bottom,
        .marginLeft = margins.left,
        .keyboard = LayerShellKeyboard::None,
        .defaultWidth = surfaceWidth,
        .defaultHeight = surfaceHeightForOutput(output.output),
        .alphaBlur = true,
    };

    inst->surface = std::make_unique<LayerSurface>(m_wayland, std::move(surfaceConfig));
    inst->surface->setRenderContext(&m_renderContext);

    auto* instPtr = inst.get();
    inst->surface->setConfigureCallback([instPtr](uint32_t /*w*/, uint32_t /*h*/) {
      instPtr->surface->requestLayout();
    });
    inst->surface->setPrepareFrameCallback([this, instPtr](bool needsUpdate, bool needsLayout) {
      prepareFrame(*instPtr, needsUpdate, needsLayout);
    });
    inst->surface->setFrameTickCallback([this, instPtr](float /*deltaMs*/) {
      // The final slide tick already reports inactive, but still needs the new input region.
      updateInputRegion(*instPtr);
    });
    inst->surface->setAnimationManager(&inst->animations);

    bool ok = inst->surface->initialize(output.output);
    if (!ok) {
      kLog.warn("notification toast: failed to initialize surface on {}", output.connectorName);
      continue;
    }

    kLog.debug("notification toast: surface created on {}", output.connectorName);
    m_instances.push_back(std::move(inst));
  }
}

void NotificationToast::destroySurfaces() {
  for (auto& inst : m_instances) {
    if (inst->surface != nullptr) {
      TooltipManager::instance().forceDestroyForParent(inst->surface->layerSurface());
    }
    inst->animations.cancelAll();
    inst->inputDispatcher.setSceneRoot(nullptr);
  }
  m_instances.clear();
  m_entries.clear();
  kLog.debug("notification toast: all surfaces destroyed");
}

void NotificationToast::prepareFrame(Instance& inst, bool /*needsUpdate*/, bool needsLayout) {
  if (inst.surface == nullptr) {
    return;
  }

  const auto width = inst.surface->width();
  const auto height = inst.surface->height();
  if (width == 0 || height == 0) {
    return;
  }

  if (!m_renderContext.makeCurrent(inst.surface->renderTarget())) {
    return;
  }
  Renderer& renderer = inst.surface->renderTarget().renderer();
  const float renderScale = renderer.renderScale();
  if (std::abs(inst.sceneRenderScale - renderScale) > 0.0001F) {
    inst.sceneRenderScale = renderScale;
    inst.rebuildRequested = true;
  }

  const bool needsSceneBuild = inst.sceneRoot == nullptr
      || static_cast<uint32_t>(std::round(inst.sceneRoot->width())) != width
      || static_cast<uint32_t>(std::round(inst.sceneRoot->height())) != height;
  const bool needsRebuild = needsSceneBuild || inst.rebuildRequested;
  inst.rebuildRequested = false;

  // Generic scene graph layout dirt can come from paint-only toast interactions,
  // such as reveal clipping or hover state. Rebuilding here would restart active
  // entry/exit/countdown animations; only explicit toast rebuild requests should
  // tear down the card scene.
  if (needsRebuild) {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    alignBottomStackToPlacementBottom(m_followFocusedOutput ? inst.output : nullptr);
    buildScene(inst, width, height);
  } else if (needsLayout && inst.sceneRoot != nullptr) {
    // Control layout dirt (e.g. inline-reply Input caret/text metrics) must run here;
    // redraw-only leaves placeholder styling and a stuck caret at byte 0.
    UiPhaseScope layoutPhase(UiPhase::Layout);
    inst.sceneRoot->layout(renderer);
    inst.surface->requestRedraw();
  }
}

void NotificationToast::buildScene(Instance& inst, uint32_t width, uint32_t height) {
  uiAssertNotRendering("NotificationToast::buildScene");
  auto w = static_cast<float>(width);
  auto h = static_cast<float>(height);

  auto sceneRoot = ui::node({
      .width = w,
      .height = h,
      .configure = [&inst](Node& node) { node.setAnimationManager(&inst.animations); },
  });

  inst.inputDispatcher.setSceneRoot(sceneRoot.get());
  inst.inputDispatcher.setTextInputContext(inst.surface->wlSurface(), m_wayland.textInputService());
  inst.sceneRoot = std::move(sceneRoot);
  inst.inputDispatcher.setCursorShapeCallback([this](uint32_t serial, uint32_t shape) {
    m_wayland.setCursorShape(serial, shape);
  });
  inst.inputDispatcher.setHoverChangeCallback([raw = &inst](InputArea* /*old*/, InputArea* next) {
    TooltipManager::instance().onHoverChange(next, raw->surface->layerSurface(), raw->output);
  });

  inst.surface->setSceneRoot(inst.sceneRoot.get());

  // Build cards for any entries that already exist
  inst.cards.clear();
  inst.cards.resize(m_entries.size());
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    if (!m_entries[i].exiting
        && entryTargetsOutput(m_entries[i], inst.output)
        && hasPlacement(m_entries[i])
        && fitsOnSurface(m_entries[i], static_cast<float>(height))) {
      addCardToInstance(inst, i, true);
    }
  }

  updateInputRegion(inst);
  if (inst.pointerInside) {
    inst.inputDispatcher.pointerMotion(inst.lastPointerX, inst.lastPointerY, 0);
  }

  std::vector<uint32_t> exitingIds;
  for (const auto& entry : m_entries) {
    if (entry.exiting) {
      exitingIds.push_back(entry.content.notificationId);
    }
  }
  if (!exitingIds.empty()) {
    DeferredCall::callLater([this, exitingIds = std::move(exitingIds)] {
      for (const uint32_t id : exitingIds) {
        finishExitingEntryIfOrphaned(id);
      }
    });
  }
}

void NotificationToast::updateInputRegion(Instance& inst) const {
  if (inst.surface == nullptr) {
    return;
  }

  std::vector<InputRect> rects;
  rects.reserve(inst.cards.size());
  for (const auto& card : inst.cards) {
    if (card.card.root == nullptr) {
      continue;
    }
    if (card.card.root->width() <= 0.5F || card.card.root->height() <= 0.5F) {
      continue;
    }
    const int rx = static_cast<int>(std::floor(card.card.root->x()));
    const int ry = static_cast<int>(std::floor(card.card.root->y()));
    const int rw = std::max(1, static_cast<int>(std::ceil(card.card.root->width())));
    const int rh = std::max(1, static_cast<int>(std::ceil(card.card.root->height())));
    rects.push_back({rx, ry, rw, rh});
  }

  inst.surface->setInputRegion(rects);
}

void NotificationToast::setReplyFocused(uint32_t notificationId, int totalDuration, bool focused) {
  if (auto* popup = findEntry(notificationId); popup != nullptr) {
    popup->replyInputFocused = focused;
  }
  if (focused) {
    pauseTimeout(notificationId);
  } else {
    resumeTimeout(notificationId, totalDuration);
  }
}

void NotificationToast::invokeAction(uint32_t notificationId, const std::string& actionKey, wl_surface* sourceSurface) {
  if (actionKey == "inline-reply") {
    enterInlineReplyMode(notificationId);
    return;
  }
  const std::string activationToken = m_wayland.requestActivationToken(sourceSurface);
  if (!m_notifications.invokeAction(notificationId, actionKey, activationToken, true)) {
    if (actionKey == "default") {
      kLog.warn("notification toast: failed to invoke default action for #{}", notificationId);
    } else {
      kLog.warn("notification toast: failed to invoke action '{}' for #{}", actionKey, notificationId);
    }
  }
}

void NotificationToast::submitInlineReply(
    uint32_t notificationId, const std::string& replyText, wl_surface* sourceSurface
) {
  std::string text = replyText;
  if (StringUtils::isBlank(text)) {
    for (auto& inst : m_instances) {
      if (auto* state = findCardState(*inst, notificationId); state != nullptr && state->card.replyInput != nullptr) {
        text = state->card.replyInput->value();
        break;
      }
    }
  }

  if (StringUtils::isBlank(text)) {
    return;
  }

  const std::string activationToken = m_wayland.requestActivationToken(sourceSurface);
  if (!m_notifications.invokeInlineReply(notificationId, text, activationToken, true)) {
    kLog.warn("notification toast: failed to invoke inline-reply for #{}", notificationId);
  }
}

void NotificationToast::enterInlineReplyMode(uint32_t notificationId) {
  for (auto& inst : m_instances) {
    if (inst->sceneRoot == nullptr) {
      continue;
    }
    for (std::size_t ci = 0; ci < inst->cards.size() && ci < m_entries.size(); ++ci) {
      if (m_entries[ci].content.notificationId != notificationId) {
        continue;
      }
      auto& cs = inst->cards[ci];
      cs.replyMode = true;
      if (cs.card.actionsRow != nullptr) {
        cs.card.actionsRow->setVisible(false);
        cs.card.actionsRow->setParticipatesInLayout(false);
      }
      if (cs.card.replyRow != nullptr) {
        cs.card.replyRow->setVisible(true);
        cs.card.replyRow->setParticipatesInLayout(true);
      }
      if (inst->surface != nullptr) {
        inst->surface->requestLayout();
      }
    }
    syncKeyboardInteractivity(*inst);
  }
}

bool NotificationToast::isInlineReplyInputArea(const Instance& inst, const InputArea* area) {
  if (area == nullptr) {
    return false;
  }
  return std::ranges::any_of(inst.cards, [&](const auto& cs) {
    return cs.card.replyInput != nullptr && cs.card.replyInput->inputArea() == area;
  });
}

void NotificationToast::clearInlineReplyFocus(Instance& inst) {
  if (!isInlineReplyInputArea(inst, inst.inputDispatcher.focusedArea())) {
    return;
  }
  inst.inputDispatcher.setFocus(nullptr);
  if (inst.surface != nullptr) {
    inst.surface->requestRedraw();
  }
}

bool NotificationToast::inputAreaBelongsToCard(const Instance::CardState& card, const InputArea* area) {
  if (area == nullptr || card.card.root == nullptr) {
    return false;
  }
  for (const Node* node = area; node != nullptr; node = node->parent()) {
    if (node == card.card.root) {
      return true;
    }
  }
  return false;
}

bool NotificationToast::pointerHitsInlineReplyInput(const Instance& inst, const Node* hit) {
  if (hit == nullptr) {
    return false;
  }
  for (const Node* node = hit; node != nullptr; node = node->parent()) {
    for (const auto& cs : inst.cards) {
      if (cs.card.replyInput == nullptr) {
        continue;
      }
      if (node == cs.card.replyInput || node == cs.card.replyInput->inputArea()) {
        return true;
      }
    }
  }
  return false;
}

void NotificationToast::syncKeyboardInteractivity(Instance& inst) const {
  if (inst.surface == nullptr) {
    return;
  }

  bool needsKeyboard = false;
  for (std::size_t ci = 0; ci < inst.cards.size() && ci < m_entries.size(); ++ci) {
    if (inst.cards[ci].replyMode) {
      needsKeyboard = true;
      break;
    }
  }

  inst.surface->setKeyboardInteractivity(needsKeyboard ? LayerShellKeyboard::OnDemand : LayerShellKeyboard::None);
}

bool NotificationToast::onKeyboardEvent(const KeyboardEvent& event) {
  wl_surface* const kbSurface = m_wayland.lastKeyboardSurface();
  if (kbSurface == nullptr) {
    return false;
  }

  Instance* target = nullptr;
  for (auto& inst : m_instances) {
    if (inst->surface != nullptr && inst->surface->wlSurface() == kbSurface) {
      target = inst.get();
      break;
    }
  }
  if (target == nullptr) {
    return false;
  }

  InputArea* const focused = target->inputDispatcher.focusedArea();
  if (focused == nullptr) {
    return false;
  }
  bool replyInputActive = false;
  for (std::size_t ci = 0; ci < target->cards.size() && ci < m_entries.size(); ++ci) {
    const auto& cs = target->cards[ci];
    if (cs.card.replyInput != nullptr && cs.card.replyInput->inputArea() == focused) {
      replyInputActive = true;
      break;
    }
  }
  if (!replyInputActive) {
    return false;
  }

  target->inputDispatcher.keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
  if (target->sceneRoot != nullptr
      && (target->sceneRoot->paintDirty() || target->sceneRoot->layoutDirty())
      && target->surface != nullptr) {
    target->surface->requestRedraw();
  }
  return true;
}

// --- Pointer events ---

bool NotificationToast::onPointerEvent(const PointerEvent& event) {
  if (event.type == PointerEvent::Type::Button && event.pressed) {
    for (auto& inst : m_instances) {
      if (inst->surface == nullptr) {
        continue;
      }
      if (event.surface != inst->surface->wlSurface()) {
        clearInlineReplyFocus(*inst);
        continue;
      }
      if (inst->sceneRoot != nullptr) {
        Node* const hit =
            Node::hitTest(inst->sceneRoot.get(), static_cast<float>(event.sx), static_cast<float>(event.sy));
        if (!pointerHitsInlineReplyInput(*inst, hit)) {
          clearInlineReplyFocus(*inst);
        }
      }
    }
  }

  bool consumed = false;

  for (auto& inst : m_instances) {
    switch (event.type) {
    case PointerEvent::Type::Enter:
      if (event.surface == inst->surface->wlSurface()) {
        inst->pointerInside = true;
        inst->lastPointerX = static_cast<float>(event.sx);
        inst->lastPointerY = static_cast<float>(event.sy);
        inst->inputDispatcher.pointerEnter(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
      }
      break;
    case PointerEvent::Type::Leave:
      if (event.surface == inst->surface->wlSurface()) {
        inst->pointerInside = false;
        resetInstanceHover(*inst, true);
        clearInlineReplyFocus(*inst);
        inst->inputDispatcher.pointerLeave();
      }
      break;
    case PointerEvent::Type::Motion:
      if (inst->pointerInside) {
        inst->lastPointerX = static_cast<float>(event.sx);
        inst->lastPointerY = static_cast<float>(event.sy);
        inst->inputDispatcher.pointerMotion(static_cast<float>(event.sx), static_cast<float>(event.sy), 0);
      }
      break;
    case PointerEvent::Type::Button:
      if (inst->pointerInside) {
        inst->lastPointerX = static_cast<float>(event.sx);
        inst->lastPointerY = static_cast<float>(event.sy);
        const bool pressed = event.pressed;
        inst->inputDispatcher.pointerMotion(static_cast<float>(event.sx), static_cast<float>(event.sy), event.serial);
        inst->inputDispatcher.pointerButton(
            static_cast<float>(event.sx), static_cast<float>(event.sy), event.button, pressed, event.serial, event.time,
            event.touch
        );
        consumed = true;
      }
      break;
    case PointerEvent::Type::Axis:
      break;
    }

    // Hover state changes on child controls (buttons, close icons) can mark the tree
    // layoutDirty, but toast cards do not actually change geometry on hover, and
    // requestLayout() here would tear down the whole scene via buildScene(), killing
    // any in-flight entry/exit/slide/countdown animations. Treat pointer-driven dirt
    // as a redraw.
    if (inst->sceneRoot != nullptr && (inst->sceneRoot->paintDirty() || inst->sceneRoot->layoutDirty())) {
      inst->surface->requestRedraw();
    }
  }

  return consumed;
}