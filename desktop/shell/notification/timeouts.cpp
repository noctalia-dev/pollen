#include "shell/notification/timeouts.h"

#include "core/deferred_call.h"
#include "notification/notification_manager.h"
#include "shell/notification/surfaces.h"

#include <algorithm>
#include <cmath>
#include <utility>

ToastTimeouts::ToastTimeouts(
    NotificationManager& notifications, const ToastSurfaces& surfaces, std::function<void()> hoverEnded
)
    : m_notifications(notifications), m_surfaces(surfaces), m_hoverEnded(std::move(hoverEnded)) {}

ToastTimeouts::Timeout* ToastTimeouts::find(std::uint32_t id) {
  const auto it = m_timeouts.find(id);
  return it != m_timeouts.end() ? &it->second : nullptr;
}

void ToastTimeouts::reset(std::uint32_t id, int durationMs) {
  auto& timeout = m_timeouts[id];
  timeout.durationMs = durationMs;
  timeout.remaining = 1.0F;
}

void ToastTimeouts::forget(std::uint32_t id) { m_timeouts.erase(id); }

bool ToastTimeouts::isHovered(std::uint32_t id) const {
  const auto it = m_timeouts.find(id);
  return it != m_timeouts.end() && it->second.hovered;
}

bool ToastTimeouts::isPaused(std::uint32_t id) const {
  const auto it = m_timeouts.find(id);
  return it != m_timeouts.end() && (it->second.hovered || it->second.replyFocused);
}

void ToastTimeouts::countdownTick(std::uint32_t id, float remaining) {
  if (auto* timeout = find(id); timeout != nullptr) {
    timeout->remaining = remaining;
  }
}

void ToastTimeouts::showOn(ToastSurface& surface, std::uint32_t id) const {
  const auto& timeout = m_timeouts.at(id);
  if (timeout.durationMs < 0) {
    // Persistent toasts keep a full bar.
    surface.setProgress(id, 1.0F);
  } else if (isPaused(id)) {
    surface.setProgress(id, timeout.remaining);
  } else {
    surface.startCountdown(id, timeout.remaining, timeout.durationMs);
  }
}

void ToastTimeouts::restart(std::uint32_t id) {
  auto& timeout = m_timeouts.at(id);
  timeout.remaining = 1.0F;
  if (timeout.durationMs > 0) {
    m_notifications.resumeExpiry(id, timeout.durationMs);
  }
}

void ToastTimeouts::handOver(std::uint32_t id) {
  const auto& timeout = m_timeouts.at(id);
  if (timeout.durationMs > 0) {
    m_notifications.resumeExpiry(
        id, static_cast<std::int32_t>(std::ceil(static_cast<float>(timeout.durationMs) * timeout.remaining))
    );
  }
}

void ToastTimeouts::hoverChanged(std::uint32_t id, bool hovered) {
  auto* timeout = find(id);
  if (timeout == nullptr) {
    return;
  }

  if (hovered) {
    timeout->hoverResetPending = false;
    timeout->hoverResetToken += 1;
    timeout->hoverOwners += 1;
    if (timeout->hoverOwners == 1 && !timeout->hovered) {
      timeout->hovered = true;
      pause(id);
    }
    return;
  }

  timeout->hoverOwners = std::max(0, timeout->hoverOwners - 1);
  if (timeout->hoverOwners > 0) {
    return;
  }
  timeout->hoverResetPending = true;
  const std::uint64_t resetToken = ++timeout->hoverResetToken;
  DeferredCall::callLater([this, id, resetToken] {
    const auto* deferred = find(id);
    if (deferred == nullptr
        || !deferred->hoverResetPending
        || deferred->hoverResetToken != resetToken
        || deferred->hoverOwners > 0) {
      return;
    }
    clearHover(id);
    resume(id);
    m_hoverEnded();
  });
}

void ToastTimeouts::clearInput(std::uint32_t id) {
  clearHover(id);
  if (auto* timeout = find(id); timeout != nullptr) {
    timeout->replyFocused = false;
  }
}

void ToastTimeouts::clearHover(std::uint32_t id) {
  if (auto* timeout = find(id); timeout != nullptr) {
    timeout->hoverOwners = 0;
    timeout->hoverResetPending = false;
    timeout->hoverResetToken += 1;
    timeout->hovered = false;
  }
}

void ToastTimeouts::replyFocusChanged(std::uint32_t id, bool focused) {
  if (auto* timeout = find(id); timeout != nullptr) {
    timeout->replyFocused = focused;
  }
  if (focused) {
    pause(id);
  } else {
    resume(id);
  }
}

void ToastTimeouts::pause(std::uint32_t id) {
  for (const auto& surface : m_surfaces) {
    surface->stopCountdown(id);
  }
  m_notifications.pauseExpiry(id);
}

void ToastTimeouts::resume(std::uint32_t id) {
  const auto* timeout = find(id);
  if (timeout == nullptr || timeout->durationMs < 0 || timeout->hovered || timeout->replyFocused) {
    return;
  }
  const float remaining = timeout->remaining;
  if (remaining <= 0.0F) {
    m_notifications.resumeExpiry(id, 0);
    return;
  }
  const int remainingMs = std::max(1, static_cast<int>(std::ceil(static_cast<float>(timeout->durationMs) * remaining)));
  m_notifications.resumeExpiry(id, remainingMs);
  for (const auto& surface : m_surfaces) {
    surface->startCountdown(id, remaining, timeout->durationMs);
  }
}
