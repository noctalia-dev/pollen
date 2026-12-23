#pragma once

#include "core/timer_manager.h"
#include "notification/notification.h"
#include "shell/notification/card.h"
#include "shell/notification/icons.h"
#include "shell/notification/stack.h"
#include "shell/notification/style.h"
#include "shell/notification/surface.h"
#include "ui/signal.h"

#include <memory>
#include <string_view>
#include <vector>

class ConfigService;
class CompositorPlatform;
class HttpClient;
class NotificationManager;
class RenderContext;
class WaylandConnection;
enum class NotificationEvent;
struct KeyboardEvent;
struct PointerEvent;
struct WaylandOutput;
struct wl_output;
struct wl_surface;

class NotificationToast {
public:
  NotificationToast(
      WaylandConnection& wayland, CompositorPlatform& platform, ConfigService& config,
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

  bool onPointerEvent(const PointerEvent& event);
  bool onKeyboardEvent(const KeyboardEvent& event);

private:
  static constexpr float kQueuedY = -1.0F;

  // Per-notification visual state (shared across all surfaces)
  struct PopupEntry {
    ToastContent content;
    NotificationDndPolicy dndPolicy = NotificationDndPolicy::Respect;
    wl_output* targetOutput = nullptr;
    float remainingProgress = 1.0F;
    bool entryRevealed = false;            // true once an entry reveal animation finished; rebuilds then skip it
    toast_stack::Slot slot{.y = kQueuedY}; // stable position while visible; negative = queued/off-screen
    bool exiting = false;
    bool hovered = false; // pointer is currently over the card on some surface
    int hoverOwners = 0;
    std::uint64_t hoverResetToken = 0;
    bool hoverResetPending = false;
    bool replyInputFocused = false;
    Timer exitFallbackTimer;
  };

  void onNotificationEvent(const Notification& n, NotificationEvent event);
  void updatePopup(const Notification& n);
  void schedulePendingAdds();
  void flushPendingAdds();
  void addPopup(const Notification& n);
  void dismissPopup(std::size_t index);
  void requestClose(uint32_t notificationId, CloseReason reason);
  void removePopup(uint32_t notificationId);
  void finishRemoval(uint32_t notificationId);
  void finishExitingEntryIfOrphaned(uint32_t notificationId);
  void invokeAction(uint32_t notificationId, const std::string& actionKey, wl_surface* sourceSurface);
  void setReplyFocused(uint32_t notificationId, int totalDuration, bool focused);
  void submitInlineReply(uint32_t notificationId, const std::string& replyText, wl_surface* sourceSurface);

  void ensureSurfaces();
  void clearSurfaces();
  void destroySurfaces();
  void rebuildCards(ToastSurface& surface);
  void addCard(ToastSurface& surface, std::size_t entryIndex, bool fromSceneRebuild);
  void removeCard(ToastSurface& surface, const PopupEntry& entry);
  void syncEntryVisibility(std::size_t entryIndex);

  PopupEntry* findEntry(uint32_t notificationId);
  void beginPopupHover(uint32_t notificationId);
  void endPopupHover(uint32_t notificationId, int totalDuration);
  void resetPopupHover(uint32_t notificationId, int totalDuration, bool resumeTimer);
  void resetSurfaceHover(const ToastSurface& surface);
  void pauseTimeout(uint32_t notificationId);
  void resumeTimeout(uint32_t notificationId, int totalDuration);
  // Takes the entry off screen until a slot opens, freezing its expiry so it cannot run out unseen.
  void queueEntry(PopupEntry& entry);
  bool revealQueuedEntries();
  void enforceMaxVisible();
  void collapseStack();
  void collapseStackOn(wl_output* targetOutput);
  void reflowNewestOnEdge();
  bool hasPlacement(const PopupEntry& entry) const;
  bool canKeepPlacement(const PopupEntry& entry) const;
  bool shouldShowOn(const PopupEntry& entry, const ToastSurface& surface) const;
  float cardSurfaceY(const ToastSurface& surface, std::size_t entryIndex) const;
  bool shouldRenderOnOutput(const WaylandOutput& output) const;
  bool entryTargetsOutput(const PopupEntry& entry, wl_output* output) const;
  bool isPlacedOn(const PopupEntry& entry, wl_output* output) const;
  toast_stack::Area stackArea(wl_output* output) const;
  std::vector<toast_stack::Slot> occupiedSlots(wl_output* output) const;
  bool isNewestOnEdge() const;
  ToastStyle style() const;
  void refreshEntryGeometry(PopupEntry& entry) const;
  float maxPlacementBottom(wl_output* output) const;
  void alignBottomStackToPlacementBottom(wl_output* output);
  std::optional<float> findPlacementY(const PopupEntry& entry) const;
  uint32_t surfaceHeightForOutput(wl_output* output) const;
  // Configured render scale of a notification output, for pre-surface sizing.
  float notificationScale() const;

  WaylandConnection& m_wayland;
  CompositorPlatform& m_platform;
  ConfigService& m_config;
  Signal<>::ScopedConnection m_appIconColorizeConn;
  NotificationManager& m_notifications;
  RenderContext& m_renderContext;
  ToastIcons m_icons;
  ToastCardBuilder m_cards;
  ToastSurface::Callbacks m_surfaceCallbacks;

  std::vector<PopupEntry> m_entries;
  std::vector<Notification> m_pendingAdds;
  bool m_pendingAddsScheduled = false;
  std::vector<std::unique_ptr<ToastSurface>> m_surfaces;
  int m_callbackToken = -1;
  std::string m_lastPosition;
  std::vector<std::string> m_lastMonitorSelectors;
  bool m_followFocusedOutput = false;
  wl_output* m_focusedOutput = nullptr;
};
