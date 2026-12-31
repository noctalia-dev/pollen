#pragma once

#include "core/timer_manager.h"
#include "notification/notification.h"
#include "shell/notification/card.h"
#include "shell/notification/icons.h"
#include "shell/notification/stack.h"
#include "shell/notification/style.h"
#include "shell/notification/surfaces.h"
#include "shell/notification/timeouts.h"
#include "ui/signal.h"

#include <optional>
#include <string>
#include <vector>

class ConfigService;
namespace umbriel {
  class DesktopState;
}
class HttpClient;
class NotificationManager;
class RenderContext;
class WaylandConnection;
enum class NotificationEvent;
struct wl_output;
struct wl_surface;

class NotificationToast {
public:
  NotificationToast(
      WaylandConnection& wayland, umbriel::DesktopState& platform, ConfigService& config,
      NotificationManager& notifications, RenderContext& renderContext, HttpClient& httpClient
  );
  ~NotificationToast();

  NotificationToast(const NotificationToast&) = delete;
  NotificationToast& operator=(const NotificationToast&) = delete;

  void initialize();
  void onConfigReload();
  void onOutputChange();
  void hideDndSuppressed();
  void requestLayout();
  void requestRedraw();

  // Input goes to the surfaces directly.
  ToastSurfaces& surfaces() noexcept { return m_surfaces; }

private:
  static constexpr float kQueuedY = -1.0F;

  // Per-notification visual state (shared across all surfaces)
  struct PopupEntry {
    ToastContent content;
    NotificationDndPolicy dndPolicy = NotificationDndPolicy::Respect;
    wl_output* targetOutput = nullptr;
    bool entryRevealed = false;            // true once an entry reveal animation finished; rebuilds then skip it
    toast_stack::Slot slot{.y = kQueuedY}; // stable position while visible; negative = queued/off-screen
    bool exiting = false;
    Timer exitFallbackTimer;
  };

  void onNotificationEvent(const Notification& n, NotificationEvent event);
  void updatePopup(const Notification& n);
  void schedulePendingAdds();
  void flushPendingAdds();
  void addPopup(const Notification& n);
  void requestClose(uint32_t notificationId, CloseReason reason);
  void removePopup(uint32_t notificationId);
  void checkExit(uint32_t notificationId);
  void finishRemoval(uint32_t notificationId);
  void finishExitingEntryIfOrphaned(uint32_t notificationId);
  void invokeAction(uint32_t notificationId, const std::string& actionKey, wl_surface* sourceSurface);
  void submitInlineReply(uint32_t notificationId, const std::string& replyText, wl_surface* sourceSurface);

  void ensureSurfaces();
  void rebuildCards(ToastSurface& surface);
  void addCard(ToastSurface& surface, std::size_t entryIndex, bool fromSceneRebuild);
  void removeCard(ToastSurface& surface, const PopupEntry& entry);
  void syncEntryVisibility(std::size_t entryIndex);

  PopupEntry* findEntry(uint32_t notificationId);
  void resetSurfaceHover(const ToastSurface& surface);
  // Takes the entry off screen until a slot opens, freezing its expiry so it cannot run out unseen.
  void queueEntry(PopupEntry& entry);
  bool revealQueuedEntries();
  void enforceMaxVisible();
  void collapseStack();
  void collapseStackOn(wl_output* targetOutput);
  // Packs the stack with the newest toast at the edge and refreshes which cards each surface shows.
  void reflowStack();
  // Uses the room a toast left behind.
  void restack();
  bool hasPlacement(const PopupEntry& entry) const;
  bool shouldShowOn(const PopupEntry& entry, const ToastSurface& surface) const;
  float cardSurfaceY(const ToastSurface& surface, std::size_t entryIndex) const;
  bool entryTargetsOutput(const PopupEntry& entry, wl_output* output) const;
  bool isPlacedOn(const PopupEntry& entry, wl_output* output) const;
  toast_stack::Area stackArea(wl_output* output) const;
  std::vector<toast_stack::Slot> occupiedSlots(wl_output* output) const;
  ToastStyle style() const;
  void refreshEntryGeometry(PopupEntry& entry) const;
  void alignBottomStackToPlacementBottom(wl_output* output);
  std::optional<float> findPlacementY(const PopupEntry& entry) const;

  WaylandConnection& m_wayland;
  ConfigService& m_config;
  Signal<>::ScopedConnection m_appIconColorizeConn;
  NotificationManager& m_notifications;
  RenderContext& m_renderContext;
  ToastIcons m_icons;
  ToastCardBuilder m_cards;
  ToastSurfaces m_surfaces;
  ToastTimeouts m_timeouts;

  std::vector<PopupEntry> m_entries;
  std::vector<Notification> m_pendingAdds;
  bool m_pendingAddsScheduled = false;
  int m_callbackToken = -1;
};
