#pragma once

#include <cstdint>
#include <functional>
#include <unordered_map>

class NotificationManager;
class ToastSurface;
class ToastSurfaces;

// How long each toast has left, and what pauses that: the pointer or a focused reply field. Keeps the
// countdowns on the cards and the expiry in the notification manager in step.
class ToastTimeouts {
public:
  // `hoverEnded` runs after a toast resumed because the pointer left it.
  ToastTimeouts(NotificationManager& notifications, const ToastSurfaces& surfaces, std::function<void()> hoverEnded);

  // Starts over with the full duration, -1 for a persistent toast. Keeps the hover and reply state.
  void reset(std::uint32_t id, int durationMs);
  void forget(std::uint32_t id);

  bool isHovered(std::uint32_t id) const;
  bool isPaused(std::uint32_t id) const;

  void countdownTick(std::uint32_t id, float remaining);
  // Shows the time left on a card that was just added to `surface`.
  void showOn(ToastSurface& surface, std::uint32_t id) const;

  // Gives a toast that came on screen its full duration again.
  void restart(std::uint32_t id);
  // Leaves the rest of the time to the notification manager, for a toast that goes away unread.
  void handOver(std::uint32_t id);

  // Reported per hovered part of a card, so entering the next part may come before leaving the last.
  void hoverChanged(std::uint32_t id, bool hovered);
  void clearHover(std::uint32_t id);
  // Drops hover and reply focus, for cards that are replaced.
  void clearInput(std::uint32_t id);
  void resume(std::uint32_t id);
  void replyFocusChanged(std::uint32_t id, bool focused);

private:
  struct Timeout {
    int durationMs = -1;
    float remaining = 1.0F;
    bool hovered = false; // on any surface
    int hoverOwners = 0;
    std::uint64_t hoverResetToken = 0;
    bool hoverResetPending = false;
    bool replyFocused = false;
  };

  Timeout* find(std::uint32_t id);
  void pause(std::uint32_t id);

  NotificationManager& m_notifications;
  const ToastSurfaces& m_surfaces;
  std::function<void()> m_hoverEnded;
  std::unordered_map<std::uint32_t, Timeout> m_timeouts;
};
