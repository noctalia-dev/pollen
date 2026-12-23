#include "shell/notification/notification_toast.h"

#include "config/config_service.h"
#include "config/config_types.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "notification/notification_manager.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"
#include "ui/style.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog("notification");

  constexpr auto kExitFallbackGrace = std::chrono::milliseconds(50);

} // namespace

NotificationToast::NotificationToast(
    WaylandConnection& wayland, CompositorPlatform& platform, ConfigService& config, NotificationManager& notifications,
    RenderContext& renderContext, HttpClient& httpClient
)
    : m_wayland(wayland), m_config(config), m_notifications(notifications), m_renderContext(renderContext),
      m_icons(httpClient, [this] { requestLayout(); }),
      m_cards(
          config, m_icons,
          {
              .hoverChanged = [this](
                                  uint32_t id, int durationMs, bool hovered
                              ) { m_timeouts.hoverChanged(id, durationMs, hovered); },
              .replyFocusChanged = [this](
                                       uint32_t id, int durationMs, bool focused
                                   ) { m_timeouts.replyFocusChanged(id, durationMs, focused); },
              .dismiss = [this](uint32_t id) { requestClose(id, CloseReason::Dismissed); },
              .invokeAction = [this](
                                  uint32_t id, const std::string& action, wl_surface* source
                              ) { invokeAction(id, action, source); },
              .submitReply = [this](
                                 uint32_t id, const std::string& text, wl_surface* source
                             ) { submitInlineReply(id, text, source); },
          }
      ),
      m_surfaces(
          wayland, platform, config, renderContext, m_cards,
          {
              .cardsLost = [this](ToastSurface& surface) { rebuildCards(surface); },
              .pointerLeft = [this](ToastSurface& surface) { resetSurfaceHover(surface); },
              .cardRevealed =
                  [this](uint32_t id) {
                    if (auto* popup = findEntry(id); popup != nullptr) {
                      popup->entryRevealed = true;
                    }
                  },
              .countdownTick = [this](uint32_t id, float remaining) { m_timeouts.countdownTick(id, remaining); },
              // Every surface that hosts a card runs its own countdown; closing twice is harmless. Picking one
              // to drive the close is unsafe because surfaces that can't fit the card have none.
              .countdownFinished =
                  [this](uint32_t id) {
                    DeferredCall::callLater([this, id] { requestClose(id, CloseReason::Expired); });
                  },
          }
      ),
      m_timeouts(notifications, m_surfaces, [this] { restack(); }) {
  m_appIconColorizeConn = shellAppIconColorizationChanged().connect([this] { requestLayout(); });
}

NotificationToast::~NotificationToast() {
  if (m_callbackToken >= 0) {
    m_notifications.removeEventCallback(m_callbackToken);
  }
  m_surfaces.clear();
}

void NotificationToast::initialize() {
  m_callbackToken = m_notifications.addEventCallback([this](const Notification& n, NotificationEvent event) {
    onNotificationEvent(n, event);
  });
}

void NotificationToast::onConfigReload() {
  if (m_entries.empty() && m_surfaces.empty()) {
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
      m_entries[i].slot.y = kQueuedY;
    }
  }

  const bool newestOnEdge = isNewestOnEdge();
  for (std::size_t n = 0; n < m_entries.size(); ++n) {
    const std::size_t i = newestOnEdge ? m_entries.size() - 1 - n : n;
    auto& entry = m_entries[i];
    if (entry.exiting || (!newestOnEdge && !wasPlaced[i])) {
      continue;
    }
    if (const auto placement = findPlacementY(entry); placement.has_value()) {
      entry.slot.y = *placement;
      if (!wasPlaced[i]) {
        m_timeouts.restart(entry.content.notificationId);
      }
    } else {
      queueEntry(entry);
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
  if (m_entries.empty() && m_surfaces.empty()) {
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

    const uint32_t notificationId = entry.content.notificationId;
    m_timeouts.handOver(notificationId);
    finishRemoval(notificationId);
  }
}

void NotificationToast::requestLayout() {
  for (const auto& surface : m_surfaces) {
    surface->requestRebuild();
  }
}

void NotificationToast::requestRedraw() {
  for (const auto& surface : m_surfaces) {
    surface->layer().requestRedraw();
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
  const float previousHeight = entry.slot.height;
  const bool previouslyPlaced = hasPlacement(entry);
  entry.dndPolicy = n.dndPolicy;
  m_timeouts.reset(n.id, entry.content.displayDurationMs);
  refreshEntryGeometry(entry);
  const bool heightChanged = std::abs(previousHeight - entry.slot.height) > toast_stack::kSlack;
  const bool layoutChanged = previous.appName != n.appName
      || previous.summary != n.summary
      || previous.body != n.body
      || previous.actions != n.actions
      || previous.icon != n.icon
      || previous.imageData != n.imageData
      || previous.preview != n.preview
      || previous.actionIcons != n.actionIcons
      || heightChanged
      || m_cards.showsProgress(previous) != m_cards.showsProgress(entry.content);
  const bool hovered = m_timeouts.isHovered(n.id);

  if (previouslyPlaced && !isNewestOnEdge() && !canKeepPlacement(entry)) {
    queueEntry(entry);
  }

  const int durationMs = entry.content.displayDurationMs;
  for (const auto& surface : m_surfaces) {
    const ToastCard* card = surface->findCard(n.id);
    if (card == nullptr) {
      continue;
    }
    if (layoutChanged) {
      // If the entry reveal animation was still running when this update/replace
      // arrived (e.g. Thunar replacing its USB notification mid-reveal), the rebuilt
      // card would otherwise be frozen at the partial reveal forever, leaving it
      // permanently clipped by the viewport's clipChildren scissor.
      const float reveal = card->revealed(style());
      m_timeouts.clearHover(n.id);
      restack();
      surface->rebuildCard(entry.content);
      surface->revealCard(n.id, reveal, hasPlacement(entry) ? cardSurfaceY(*surface, i) : 0.0F);
    }
    if (durationMs < 0 || hovered) {
      surface->stopCountdown(n.id);
      surface->setProgress(n.id, 1.0F);
    } else {
      surface->startCountdown(n.id, 1.0F, durationMs);
    }
    surface->flashCard(n.id);
    if (layoutChanged) {
      surface->finishCards();
    }
    surface->layer().requestRedraw();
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
  entry.slot.y = kQueuedY;
  m_notifications.pauseExpiry(entry.content.notificationId);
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
  if (findEntry(n.id) != nullptr) {
    return;
  }

  ensureSurfaces();

  PopupEntry entry{.content = ToastContent(n)};
  entry.targetOutput = m_surfaces.focusedOutput();
  entry.dndPolicy = n.dndPolicy;
  refreshEntryGeometry(entry);
  m_timeouts.reset(n.id, entry.content.displayDurationMs);
  const auto area = stackArea(entry.targetOutput);
  // The newest toast takes the edge itself; the others make room.
  const auto placement = isNewestOnEdge() ? toast_stack::findFreeY({}, entry.slot.height, area) : findPlacementY(entry);
  if (placement >= 0.0F) {
    entry.slot.y = *placement;
  } else {
    // The expiry resumes with the full duration when revealQueuedEntries() places the card.
    queueEntry(entry);
  }
  m_entries.push_back(std::move(entry));
  reflowNewestOnEdge();
  syncEntryVisibility(m_entries.size() - 1);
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
  auto* found = findEntry(notificationId);
  if (found == nullptr || found->exiting) {
    return;
  }
  auto& entry = *found;
  entry.exiting = true;
  entry.exitFallbackTimer.start(
      std::chrono::milliseconds(Style::animNormal) + kExitFallbackGrace, [this, notificationId] {
        if (findEntry(notificationId) != nullptr) {
          finishRemoval(notificationId);
          for (const auto& surface : m_surfaces) {
            surface->layer().renderNow();
          }
        }
      }
  );

  bool hadVisibleCard = false;
  for (const auto& surface : m_surfaces) {
    if (surface->findCard(notificationId) != nullptr) {
      hadVisibleCard = true;
      surface->dismissCard(notificationId, [this, notificationId] {
        DeferredCall::callLater([this, notificationId] { finishRemoval(notificationId); });
      });
    }
  }
  if (!hadVisibleCard) {
    finishRemoval(notificationId);
  }
}

void NotificationToast::finishRemoval(uint32_t notificationId) {
  const auto it = std::ranges::find_if(m_entries, [notificationId](const PopupEntry& entry) {
    return entry.content.notificationId == notificationId;
  });
  if (it == m_entries.end()) {
    return;
  }
  for (const auto& surface : m_surfaces) {
    removeCard(*surface, *it);
  }
  m_entries.erase(it);
  m_timeouts.forget(notificationId);

  if (m_entries.empty()) {
    m_surfaces.clear();
    kLog.debug("notification toast: all surfaces destroyed");
  } else {
    ensureSurfaces();
    restack();
  }
}

void NotificationToast::restack() {
  if (m_config.config().notification.collapseOnDismiss) {
    collapseStack();
  }
  if (revealQueuedEntries()) {
    reflowNewestOnEdge();
  }
  // A placed entry can overflow a shorter monitor and stay absent there while it fits a
  // taller one. Now that there is room (and any collapse repacked the stack), re-check
  // per-surface visibility so it appears on monitors where it now fits.
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    syncEntryVisibility(i);
  }
}

// --- Cards ---

void NotificationToast::addCard(ToastSurface& surface, std::size_t entryIndex, bool fromSceneRebuild) {
  auto& entry = m_entries[entryIndex];
  const uint32_t id = entry.content.notificationId;
  surface.addCard(entry.content);
  // Skip entry motion on scene rebuild once the toast has already revealed.
  const bool playEntryAnimation = !fromSceneRebuild || !entry.entryRevealed;
  surface.revealCard(id, playEntryAnimation ? 0.0F : 1.0F, cardSurfaceY(surface, entryIndex));
  m_timeouts.showOn(surface, id);
  surface.finishCards();
}

void NotificationToast::removeCard(ToastSurface& surface, const PopupEntry& entry) {
  const uint32_t id = entry.content.notificationId;
  if (surface.findCard(id) != nullptr && m_timeouts.isHovered(id)) {
    m_timeouts.clearHover(id);
    restack();
  }
  surface.removeCard(id);
}

void NotificationToast::finishExitingEntryIfOrphaned(uint32_t notificationId) {
  const auto* entry = findEntry(notificationId);
  if (entry != nullptr && entry->exiting && std::ranges::none_of(m_surfaces, [notificationId](const auto& surface) {
        return surface->findCard(notificationId) != nullptr;
      })) {
    finishRemoval(notificationId);
  }
}

void NotificationToast::rebuildCards(ToastSurface& surface) {
  alignBottomStackToPlacementBottom(m_surfaces.followsFocus() ? surface.output() : nullptr);
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    if (shouldShowOn(m_entries[i], surface)) {
      addCard(surface, i, true);
    }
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

void NotificationToast::syncEntryVisibility(std::size_t entryIndex) {
  const auto& entry = m_entries[entryIndex];
  if (entry.exiting) {
    return;
  }
  for (const auto& surface : m_surfaces) {
    if (!surface->hasScene()) {
      continue;
    }
    const bool shown = surface->findCard(entry.content.notificationId) != nullptr;
    const bool shouldShow = shouldShowOn(entry, *surface);
    if (shouldShow && !shown) {
      addCard(*surface, entryIndex, false);
    } else if (!shouldShow && shown) {
      removeCard(*surface, entry);
    }
  }
}

NotificationToast::PopupEntry* NotificationToast::findEntry(uint32_t notificationId) {
  const auto it = std::ranges::find_if(m_entries, [notificationId](const PopupEntry& entry) {
    return entry.content.notificationId == notificationId;
  });
  return it != m_entries.end() ? &*it : nullptr;
}

void NotificationToast::resetSurfaceHover(const ToastSurface& surface) {
  for (const auto& entry : m_entries) {
    const uint32_t id = entry.content.notificationId;
    if (surface.findCard(id) != nullptr && m_timeouts.isHovered(id)) {
      m_timeouts.clearHover(id);
      m_timeouts.resume(id, entry.content.displayDurationMs);
      restack();
    }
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
      return isPlacedOn(other, entry.targetOutput);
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
      const auto placement = findPlacementY(entry);
      if (!placement.has_value()) {
        continue;
      }
      entry.slot.y = *placement;
      revealed = true;
      // Restart the countdown and the manager-side expiry with the full duration now that
      // the card is actually visible, so the progress bar and manager timer still finish
      // together instead of the bar dismissing the toast early.
      m_timeouts.restart(entry.content.notificationId);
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
      return !indices.empty() && entryTargetsOutput(m_entries[i], m_entries[indices.front()].targetOutput);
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

bool NotificationToast::hasPlacement(const PopupEntry& entry) const { return !entry.exiting && entry.slot.y >= 0.0F; }

bool NotificationToast::canKeepPlacement(const PopupEntry& entry) const {
  const auto area = stackArea(entry.targetOutput);
  return hasPlacement(entry)
      && entry.slot.bottom() <= area.bottom + toast_stack::kSlack
      && std::ranges::none_of(m_entries, [&](const PopupEntry& other) {
           return &other != &entry
               && isPlacedOn(other, entry.targetOutput)
               && toast_stack::overlaps(entry.slot, other.slot, area.gap);
         });
}

bool NotificationToast::shouldShowOn(const PopupEntry& entry, const ToastSurface& surface) const {
  const auto surfaceHeight = static_cast<float>(surface.layer().height());
  if (!isPlacedOn(entry, surface.output()) || surfaceHeight <= toast_stack::kSlack) {
    return false;
  }
  // Placement Y is stored in the tallest monitor's coordinate space; for a bottom stack, map from the
  // bottom edge so shorter outputs still host the same stack.
  const ToastStyle current = style();
  const float extent =
      current.fromBottom ? m_surfaces.placementBottom(entry.targetOutput) - entry.slot.y : entry.slot.bottom();
  return extent <= current.layoutBottom(surfaceHeight) + toast_stack::kSlack;
}

bool NotificationToast::entryTargetsOutput(const PopupEntry& entry, wl_output* output) const {
  return !m_surfaces.followsFocus() || entry.targetOutput == output;
}

bool NotificationToast::isPlacedOn(const PopupEntry& entry, wl_output* output) const {
  return hasPlacement(entry) && entryTargetsOutput(entry, output);
}

toast_stack::Area NotificationToast::stackArea(wl_output* output) const {
  const ToastStyle current = style();
  return {.bottom = m_surfaces.placementBottom(output), .gap = current.gap, .fromBottom = current.fromBottom};
}

std::vector<toast_stack::Slot> NotificationToast::occupiedSlots(wl_output* output) const {
  std::vector<toast_stack::Slot> slots;
  for (const auto& entry : m_entries) {
    if (isPlacedOn(entry, output)) {
      slots.push_back(entry.slot);
    }
  }
  return slots;
}

bool NotificationToast::isNewestOnEdge() const { return m_config.config().notification.newestOnEdge; }

void NotificationToast::refreshEntryGeometry(PopupEntry& entry) const {
  ScaledRenderer measureRenderer(m_renderContext, m_surfaces.renderScale());
  entry.slot.height = m_cards.measure(measureRenderer, entry.content);
}

float NotificationToast::cardSurfaceY(const ToastSurface& surface, std::size_t entryIndex) const {
  std::vector<toast_stack::Card> cards;
  std::size_t target = 0;
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    const ToastCard* card = surface.findCard(m_entries[i].content.notificationId);
    if (card == nullptr || !hasPlacement(m_entries[i])) {
      continue;
    }
    if (i == entryIndex) {
      target = cards.size();
    }
    cards.push_back({.slot = m_entries[i].slot, .realHeight = card->height});
  }
  const float surfaceBottom = style().layoutBottom(static_cast<float>(surface.layer().height()));
  return toast_stack::surfaceY(cards, target, stackArea(m_entries[entryIndex].targetOutput), surfaceBottom);
}

void NotificationToast::alignBottomStackToPlacementBottom(wl_output* targetOutput) {
  if (!style().fromBottom) {
    return;
  }
  const float shift = toast_stack::shiftToBottom(occupiedSlots(targetOutput), stackArea(targetOutput));
  if (shift == 0.0F) {
    return;
  }
  for (auto& entry : m_entries) {
    if (!isPlacedOn(entry, targetOutput)) {
      continue;
    }
    entry.slot.y += shift;
    if (entry.slot.y < -toast_stack::kSlack) {
      queueEntry(entry);
    }
  }
}

void NotificationToast::collapseStack() {
  if (!m_surfaces.followsFocus()) {
    collapseStackOn(nullptr);
    return;
  }

  std::vector<wl_output*> targetOutputs;
  for (const auto& entry : m_entries) {
    if (!std::ranges::contains(targetOutputs, entry.targetOutput)) {
      targetOutputs.push_back(entry.targetOutput);
    }
  }
  for (wl_output* targetOutput : targetOutputs) {
    collapseStackOn(targetOutput);
  }
}

void NotificationToast::collapseStackOn(wl_output* targetOutput) {
  std::vector<std::size_t> placed;
  std::vector<toast_stack::Toast> toasts;
  for (std::size_t i = 0; i < m_entries.size(); ++i) {
    const auto& entry = m_entries[i];
    if (isPlacedOn(entry, targetOutput)) {
      placed.push_back(i);
      toasts.push_back({.slot = entry.slot, .pinned = m_timeouts.isPaused(entry.content.notificationId)});
    }
  }
  if (placed.empty()) {
    return;
  }

  const auto positions = toast_stack::collapse(toasts, stackArea(targetOutput), isNewestOnEdge());
  for (std::size_t k = 0; k < placed.size(); ++k) {
    if (positions[k].has_value()) {
      m_entries[placed[k]].slot.y = *positions[k];
    } else {
      queueEntry(m_entries[placed[k]]);
    }
  }
  for (std::size_t k = 0; k < placed.size(); ++k) {
    if (!positions[k].has_value()) {
      syncEntryVisibility(placed[k]);
    }
  }

  for (std::size_t k = 0; k < placed.size(); ++k) {
    const std::size_t i = placed[k];
    if (!hasPlacement(m_entries[i]) || std::abs(m_entries[i].slot.y - toasts[k].slot.y) < toast_stack::kSlack) {
      continue;
    }
    const uint32_t id = m_entries[i].content.notificationId;
    for (const auto& surface : m_surfaces) {
      if (surface->findCard(id) != nullptr) {
        surface->slideCard(id, cardSurfaceY(*surface, i));
      }
    }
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

std::optional<float> NotificationToast::findPlacementY(const PopupEntry& entry) const {
  return toast_stack::findFreeY(occupiedSlots(entry.targetOutput), entry.slot.height, stackArea(entry.targetOutput));
}

void NotificationToast::ensureSurfaces() {
  const bool wasFollowingFocus = m_surfaces.followsFocus();
  m_surfaces.updateFocus();
  const bool followsFocus = m_surfaces.followsFocus();
  std::vector<wl_output*> targets;
  for (auto& entry : m_entries) {
    if (followsFocus != wasFollowingFocus) {
      entry.targetOutput = m_surfaces.focusedOutput();
    } else if (followsFocus && !m_surfaces.isUsable(entry.targetOutput)) {
      entry.targetOutput = m_surfaces.focusedOutput();
      if (hasPlacement(entry)) {
        queueEntry(entry);
      }
    }
    targets.push_back(entry.targetOutput);
  }
  m_surfaces.sync(std::move(targets));
}

void NotificationToast::invokeAction(uint32_t notificationId, const std::string& actionKey, wl_surface* sourceSurface) {
  if (actionKey == "inline-reply") {
    for (const auto& surface : m_surfaces) {
      if (surface->hasScene()) {
        surface->enterReplyMode(notificationId);
      }
    }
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
    for (const auto& surface : m_surfaces) {
      if (const auto* card = surface->findCard(notificationId); card != nullptr && card->replyInput != nullptr) {
        text = card->replyInput->value();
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
