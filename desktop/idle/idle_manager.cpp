#include "idle/idle_manager.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "ext-idle-notify-v1-client-protocol.h"
#include "shell/wayland/shell_globals.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <utility>

namespace {

  constexpr Logger kLog("idle");

  constexpr std::uint32_t kHeartbeatTimeoutMs = 1000;
  constexpr double kMaxIdleTimeoutMs = static_cast<double>(std::numeric_limits<std::uint32_t>::max());

  /// Browsers renew their screensaver inhibit during long playback by dropping it and immediately
  /// taking a new one (Firefox, roughly once a minute, with gaps measured at 370-660ms). Treating such
  /// a gap as a release would restart every idle countdown on each renewal, so a release has to outlive
  /// this window. Kept just above the observed gaps: it is added latency on every genuine pause, and
  /// letting a renewal slip through only costs a countdown restart that playback would suppress anyway.
  constexpr auto kInhibitReleaseDebounce = std::chrono::milliseconds(1000);

  const ext_idle_notification_v1_listener kIdleNotificationListener = {
      .idled = &IdleManager::handleIdled,
      .resumed = &IdleManager::handleResumed,
  };

  const ext_idle_notification_v1_listener kHeartbeatListener = {
      .idled = &IdleManager::handleHeartbeatIdled,
      .resumed = &IdleManager::handleHeartbeatResumed,
  };

  std::uint32_t timeoutSecondsToMilliseconds(double timeoutSeconds) {
    const double timeoutMs = std::clamp(std::ceil(timeoutSeconds * 1000.0), 1.0, kMaxIdleTimeoutMs);
    return static_cast<std::uint32_t>(timeoutMs);
  }

} // namespace

IdleManager::IdleManager() = default;

IdleManager::~IdleManager() {
  m_onGraceEnd = {};
  clearBehaviors();
  destroyHeartbeat();
}

bool IdleManager::initialize(WaylandConnection& wayland, GraceBeginCallback onBegin, GraceEndCallback onEnd) {
  m_wayland = &wayland;
  m_shellGlobals = &wayland.extension<ShellGlobals>();
  m_onGraceBegin = std::move(onBegin);
  m_onGraceEnd = std::move(onEnd);
  if (!m_shellGlobals->hasIdleNotifier()) {
    kLog.info("idle notify protocol unavailable");
  }
  return true;
}

void IdleManager::setActionRunner(ActionRunner runner) { m_actionRunner = std::move(runner); }

void IdleManager::setLiveIdleChangeCallback(std::function<void()> callback) {
  m_onLiveIdleChange = std::move(callback);
}

void IdleManager::notifyLiveIdleChanged() {
  if (m_onLiveIdleChange) {
    m_onLiveIdleChange();
  }
}

void IdleManager::setScreenSaverInhibitLocks(std::int64_t locks) {
  const std::int64_t next = std::max<std::int64_t>(0, locks);
  if (m_screenSaverInhibitLocks == next) {
    return;
  }
  const bool wasInhibited = screenSaverInhibited();
  m_screenSaverInhibitLocks = next;

  if (m_screenSaverInhibitLocks > 0) {
    if (m_inhibitReleasePending) {
      kLog.debug("screensaver inhibit renewed within debounce; idle countdowns kept running");
      m_inhibitReleasePending = false;
      m_inhibitReleaseTimer.stop();
    }
    if (!wasInhibited) {
      // Playback started mid-fade: abort it rather than blanking the screen over a fresh video. The
      // cancelled behaviors return to Waiting and are re-armed when the inhibit is released.
      cancelActiveGrace();
      if (m_heartbeatCompositorIdle) {
        notifyLiveIdleChanged();
      }
    }
    return;
  }

  if (!wasInhibited || m_inhibitReleasePending) {
    return;
  }
  m_inhibitReleasePending = true;
  m_inhibitReleaseTimer.start(kInhibitReleaseDebounce, [this] { applyScreenSaverInhibitRelease(); });
}

void IdleManager::applyScreenSaverInhibitRelease() {
  if (!m_inhibitReleasePending) {
    return;
  }
  m_inhibitReleasePending = false;
  if (m_screenSaverInhibitLocks > 0) {
    return;
  }

  // Notifications that idled while inhibited cannot report idle again before activity resumes, so
  // restart every waiting countdown from the release. Idled behaviors keep waiting for real input to
  // run their resume action.
  kLog.debug("screensaver inhibit released; restarting idle countdowns");
  for (auto& behavior : m_behaviors) {
    if (behavior->phase == BehaviorPhase::Waiting) {
      recreateBehaviorNotification(*behavior);
    }
  }

  // The heartbeat keeps tracking the compositor while inhibited; count live idle from the release so
  // it matches the restarted countdowns.
  if (m_heartbeatCompositorIdle) {
    m_heartbeatIdleSince = std::chrono::steady_clock::now() - std::chrono::milliseconds(kHeartbeatTimeoutMs);
    notifyLiveIdleChanged();
  }
}

void IdleManager::setSessionLocked(bool locked) {
  if (m_sessionLocked == locked) {
    return;
  }
  m_sessionLocked = locked;
  if (!locked) {
    recreateBehaviorNotifications();
    return;
  }

  // Completed actions retain their effects and resume listeners; fades finish on their current schedule.
  for (auto& behavior : m_behaviors) {
    syncBehaviorNotification(*behavior);
  }
}

double IdleManager::effectiveTimeoutSeconds(const IdleBehaviorConfig& config) const {
  if (m_sessionLocked && std::isfinite(config.lockedTimeoutSeconds) && config.lockedTimeoutSeconds > 0.0) {
    return config.lockedTimeoutSeconds;
  }
  return config.timeoutSeconds;
}

std::uint32_t IdleManager::effectiveTimeoutMilliseconds(const IdleBehaviorConfig& config) const {
  const double timeout = effectiveTimeoutSeconds(config);
  if (!config.enabled || !std::isfinite(timeout) || timeout <= 0.0) {
    return 0;
  }
  return timeoutSecondsToMilliseconds(timeout);
}

void IdleManager::reload(const IdleConfig& config) {
  clearBehaviors();
  m_preActionFadeSeconds = config.preActionFadeSeconds;

  if (m_wayland == nullptr) {
    destroyHeartbeat();
    return;
  }
  if (!m_shellGlobals->hasIdleNotifier()) {
    kLog.info("idle notify protocol unavailable; idle behaviors not registered");
    destroyHeartbeat();
    return;
  }
  if (m_wayland->seat() == nullptr) {
    kLog.warn("cannot register idle behaviors without a Wayland seat");
    destroyHeartbeat();
    return;
  }

  for (const auto& behavior : config.behaviors) {
    createBehavior(behavior);
  }
  syncHeartbeat();
}

std::int64_t IdleManager::liveIdleSeconds() const noexcept {
  if (!m_heartbeatCompositorIdle || screenSaverInhibited()) {
    return 0;
  }
  const auto elapsed = std::chrono::steady_clock::now() - m_heartbeatIdleSince;
  return std::max<std::int64_t>(1, std::chrono::duration_cast<std::chrono::seconds>(elapsed).count());
}

void IdleManager::syncHeartbeat() {
  destroyHeartbeat();
  if (m_wayland == nullptr || !m_shellGlobals->hasIdleNotifier() || m_wayland->seat() == nullptr) {
    m_heartbeatCompositorIdle = false;
    return;
  }

  m_heartbeatNotification = m_shellGlobals->createIdleNotification(kHeartbeatTimeoutMs);
  if (m_heartbeatNotification == nullptr) {
    kLog.warn("failed to register idle heartbeat for live status");
    return;
  }

  ext_idle_notification_v1_add_listener(m_heartbeatNotification, &kHeartbeatListener, this);
  kLog.debug("registered idle heartbeat ({}ms)", kHeartbeatTimeoutMs);
}

void IdleManager::destroyHeartbeat() {
  if (m_heartbeatNotification != nullptr) {
    ext_idle_notification_v1_destroy(m_heartbeatNotification);
    m_heartbeatNotification = nullptr;
  }
  m_heartbeatCompositorIdle = false;
}

void IdleManager::clearBehaviors() {
  cancelActiveGrace();
  for (auto& behavior : m_behaviors) {
    if (behavior->notification != nullptr) {
      ext_idle_notification_v1_destroy(behavior->notification);
      behavior->notification = nullptr;
    }
  }
  m_behaviors.clear();
}

void IdleManager::recreateBehaviorNotification(BehaviorState& behavior) {
  if (m_wayland == nullptr || !m_shellGlobals->hasIdleNotifier() || m_wayland->seat() == nullptr) {
    return;
  }

  // Unlock re-arms without a compositor resume event. Undo screen_off first (desktop-idle).
  if (behavior.phase == BehaviorPhase::Idled) {
    runResumeBehavior(behavior);
  }

  if (behavior.notification != nullptr) {
    ext_idle_notification_v1_destroy(behavior.notification);
    behavior.notification = nullptr;
  }
  behavior.notificationTimeoutMs = 0;
  behavior.phase = BehaviorPhase::Waiting;

  const auto timeoutMs = effectiveTimeoutMilliseconds(behavior.config);
  if (timeoutMs == 0) {
    return;
  }

  behavior.notification = m_shellGlobals->createIdleNotification(timeoutMs);
  if (behavior.notification == nullptr) {
    kLog.warn("failed to re-register idle behavior '{}'", behavior.config.name);
    return;
  }
  behavior.notificationTimeoutMs = timeoutMs;
  ext_idle_notification_v1_add_listener(behavior.notification, &kIdleNotificationListener, &behavior);
}

void IdleManager::syncBehaviorNotification(BehaviorState& behavior) {
  if (behavior.phase == BehaviorPhase::Waiting
      && behavior.notificationTimeoutMs != effectiveTimeoutMilliseconds(behavior.config)) {
    recreateBehaviorNotification(behavior);
  }
}

void IdleManager::recreateBehaviorNotifications() {
  if (m_wayland == nullptr || !m_shellGlobals->hasIdleNotifier() || m_wayland->seat() == nullptr) {
    return;
  }

  cancelActiveGrace();
  for (auto& behavior : m_behaviors) {
    recreateBehaviorNotification(*behavior);
  }
  kLog.debug("idle behavior notifications re-armed");
}

void IdleManager::createBehavior(const IdleBehaviorConfig& config) {
  if (!config.enabled) {
    return;
  }
  if (!std::isfinite(config.timeoutSeconds) || config.timeoutSeconds < 0.0) {
    kLog.warn("idle behavior '{}' ignored: timeout must be >= 0 seconds", config.name);
    return;
  }
  if (!std::isfinite(config.lockedTimeoutSeconds) || config.lockedTimeoutSeconds < 0.0) {
    kLog.warn("idle behavior '{}' ignored: locked timeout must be >= 0 seconds", config.name);
    return;
  }
  if (config.timeoutSeconds == 0.0 && config.lockedTimeoutSeconds == 0.0) {
    kLog.debug("idle behavior '{}' disabled by zero timeout", config.name);
    return;
  }
  auto resolved = resolveIdleBehaviorActions(config);
  if (resolved.idleAction.kind == IdleActionKind::None) {
    kLog.warn("idle behavior '{}' ignored: needs an action", config.name);
    return;
  }

  auto behavior = std::make_unique<BehaviorState>();
  behavior->owner = this;
  behavior->config = config;
  behavior->actions = std::move(resolved);
  recreateBehaviorNotification(*behavior);
  kLog.info(
      "registered idle behavior '{}' timeout={}s locked_timeout={}s", config.name, config.timeoutSeconds,
      config.lockedTimeoutSeconds
  );
  m_behaviors.push_back(std::move(behavior));
}

void IdleManager::runResumeBehavior(const BehaviorState& behavior) const {
  const auto& actions = behavior.actions;
  runAction(behavior.config, actions.resumeAction, "native resume action");
  if (!actions.resumeCommand.empty()) {
    runAction(behavior.config, {.kind = IdleActionKind::Command, .command = actions.resumeCommand}, "resume command");
  }
}

void IdleManager::runAction(
    const IdleBehaviorConfig& behavior, const IdleActionRequest& action, std::string_view description
) const {
  if (action.kind != IdleActionKind::None && (!m_actionRunner || !m_actionRunner(behavior, action))) {
    kLog.warn("idle behavior '{}' {} failed", behavior.name, description);
  }
}

void IdleManager::cancelActiveGrace() {
  if (!hasActiveGrace()) {
    return;
  }
  for (auto* behavior : m_graceBehaviors) {
    behavior->phase = BehaviorPhase::Waiting;
  }
  m_graceBehaviors.clear();
  m_graceFallbackTimer.stop();
  m_graceGeneration.reset();
  if (m_onGraceEnd) {
    m_onGraceEnd(GraceEnd::Hide);
  }
}

void IdleManager::graceFadeComplete() {
  if (!hasActiveGrace()) {
    return;
  }
  auto behaviors = std::exchange(m_graceBehaviors, {});
  m_graceFallbackTimer.stop();
  m_graceGeneration.reset();

  // A concurrent lock must gate even an opted-out suspend. Keep every resume listener (desktop-idle).
  const IdleBehaviorConfig* lock = nullptr;
  const IdleBehaviorConfig* suspend = nullptr;
  std::erase_if(behaviors, [&](BehaviorState* behavior) {
    behavior->phase = BehaviorPhase::Idled;
    kLog.info("idle behavior '{}' triggered after pre-action fade", behavior->config.name);
    switch (behavior->actions.idleAction.kind) {
    case IdleActionKind::Lock:
      lock = &behavior->config;
      return true;
    case IdleActionKind::Suspend:
      suspend = &behavior->config;
      return true;
    case IdleActionKind::LockAndSuspend:
      lock = suspend = &behavior->config;
      return true;
    case IdleActionKind::None:
    case IdleActionKind::Command:
    case IdleActionKind::ScreenOff:
    case IdleActionKind::ScreenOn:
      break;
    }
    return false;
  });

  if (m_onGraceEnd) {
    m_onGraceEnd(lock ? GraceEnd::HoldForLock : GraceEnd::Hide);
  }
  for (const auto* behavior : behaviors) {
    runAction(behavior->config, behavior->actions.idleAction);
  }
  if (suspend) {
    runAction(*suspend, {.kind = lock ? IdleActionKind::LockAndSuspend : IdleActionKind::Suspend, .command = {}});
  } else if (lock) {
    runAction(*lock, {.kind = IdleActionKind::Lock, .command = {}});
  }
}

void IdleManager::joinActiveGrace(BehaviorState& behavior) {
  if (std::ranges::contains(m_graceBehaviors, &behavior)) {
    return;
  }
  behavior.phase = BehaviorPhase::Fading;
  m_graceBehaviors.push_back(&behavior);
}

void IdleManager::handleIdled(void* data, ext_idle_notification_v1* /*notification*/) {
  auto* behavior = static_cast<BehaviorState*>(data);
  if (behavior == nullptr || behavior->owner == nullptr) {
    return;
  }
  if (behavior->phase != BehaviorPhase::Waiting) {
    return;
  }

  IdleManager& self = *behavior->owner;
  if (self.screenSaverInhibited()) {
    kLog.info(
        "idle behavior '{}' suppressed (screensaver inhibit locks={}{})", behavior->config.name,
        self.m_screenSaverInhibitLocks, self.m_inhibitReleasePending ? ", release pending" : ""
    );
    // Leave the notification idled: real input re-arms it in the compositor, and the inhibit release
    // restarts it. Recreating it here would restart the countdown on every inhibit renewal.
    return;
  }

  const float fadeSec = self.m_preActionFadeSeconds;
  if (fadeSec > 0.0005F) {
    assert(self.m_onGraceBegin);
    if (self.hasActiveGrace()) {
      self.joinActiveGrace(*behavior);
      kLog.info("idle behavior '{}' joined active pre-action fade", behavior->config.name);
      return;
    }

    const int fadeMs = static_cast<int>(std::lround(static_cast<double>(fadeSec) * 1000.0));
    const auto fade = std::chrono::milliseconds(std::clamp(fadeMs, 1, 600000));
    kLog.info("idle behavior '{}' pre-action fade {}ms", behavior->config.name, fade.count());
    self.joinActiveGrace(*behavior);
    self.m_graceGeneration = std::make_shared<int>(0);
    self.m_graceFallbackTimer.start(fade + std::chrono::milliseconds(250), [&self] {
      kLog.debug("idle pre-action fade fallback completed");
      self.graceFadeComplete();
    });
    self.m_onGraceBegin(behavior->config.name, fade, [ptr = &self, generation = std::weak_ptr(self.m_graceGeneration)] {
      DeferredCall::callLater([ptr, generation] {
        if (!generation.expired()) {
          ptr->graceFadeComplete();
        }
      });
    });
    return;
  }

  behavior->phase = BehaviorPhase::Idled;
  kLog.info("idle behavior '{}' triggered", behavior->config.name);
  self.runAction(behavior->config, behavior->actions.idleAction);
}

void IdleManager::handleResumed(void* data, ext_idle_notification_v1* /*notification*/) {
  auto* behavior = static_cast<BehaviorState*>(data);
  if (behavior == nullptr || behavior->owner == nullptr) {
    return;
  }

  IdleManager& self = *behavior->owner;
  if (behavior->phase == BehaviorPhase::Fading) {
    kLog.info("idle behavior '{}' pre-action fade cancelled (user active)", behavior->config.name);
    self.cancelActiveGrace();
    for (auto& pending : self.m_behaviors) {
      self.syncBehaviorNotification(*pending);
    }
    return;
  }

  if (behavior->phase != BehaviorPhase::Idled) {
    return;
  }

  behavior->phase = BehaviorPhase::Waiting;
  kLog.info("idle behavior '{}' resumed", behavior->config.name);
  self.runResumeBehavior(*behavior);
  self.syncBehaviorNotification(*behavior);
}

void IdleManager::handleHeartbeatIdled(void* data, ext_idle_notification_v1* /*notification*/) {
  auto* self = static_cast<IdleManager*>(data);
  if (self == nullptr) {
    return;
  }
  // Record idle even while inhibited: ext-idle-notify cannot resend `idled` without an intervening
  // `resumed`, so dropping it here would strand the live status at active until real input.
  self->m_heartbeatCompositorIdle = true;
  // The compositor reports idle only once the heartbeat timeout has already elapsed.
  self->m_heartbeatIdleSince = std::chrono::steady_clock::now() - std::chrono::milliseconds(kHeartbeatTimeoutMs);
  if (!self->screenSaverInhibited()) {
    self->notifyLiveIdleChanged();
  }
}

void IdleManager::handleHeartbeatResumed(void* data, ext_idle_notification_v1* /*notification*/) {
  auto* self = static_cast<IdleManager*>(data);
  if (self == nullptr) {
    return;
  }
  self->m_heartbeatCompositorIdle = false;
  self->notifyLiveIdleChanged();
}
