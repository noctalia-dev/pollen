#include "render/animation/animation_manager.h"

#include "render/animation/motion_service.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace {
  // Apply the target now, but keep the completion cancellable until the next tick.
  void snapToEnd(Animation& animation) {
    animation.startValue = animation.endValue;
    animation.initialVelocity = 0.0F;
    animation.durationMs = 0.0F;
    if (animation.setter) {
      animation.setter(animation.endValue);
    }
  }
} // namespace

AnimationManager::AnimationManager() { MotionService::instance().registerManager(this); }

AnimationManager::~AnimationManager() { MotionService::instance().unregisterManager(this); }

AnimationManager::Id AnimationManager::animate(
    float from, float to, float durationMs, Easing easing, std::function<void(float)> setter,
    std::function<void()> onComplete, const void* owner
) {
  return animateInternal(from, to, durationMs, easing, std::move(setter), std::move(onComplete), owner, true, true);
}

AnimationManager::Id AnimationManager::animateTimer(
    float from, float to, float durationMs, Easing easing, std::function<void(float)> setter,
    std::function<void()> onComplete, const void* owner
) {
  return animateInternal(from, to, durationMs, easing, std::move(setter), std::move(onComplete), owner, false, false);
}

AnimationManager::Id AnimationManager::animateInternal(
    float from, float to, float durationMs, Easing easing, std::function<void(float)> setter,
    std::function<void()> onComplete, const void* owner, bool scaleDuration, bool respectMotionEnabled
) {
  const auto& motion = MotionService::instance();
  Animation animation{
      .startValue = from,
      .endValue = to,
      .durationMs = scaleDuration ? durationMs / motion.speed() : durationMs,
      .startedAt = Animation::Clock::now(),
      .easing = easing,
      .setter = std::move(setter),
      .onComplete = std::move(onComplete),
  };
  if (respectMotionEnabled && !motion.enabled()) {
    snapToEnd(animation);
    if (!animation.onComplete) {
      return 0;
    }
  } else if (animation.durationMs <= 0.0F) {
    snapToEnd(animation);
    if (animation.onComplete) {
      animation.onComplete();
    }
    return 0;
  }

  const Id id = m_nextId++;
  m_animations.push_back({id, owner, respectMotionEnabled, std::move(animation)});
  return id;
}

bool AnimationManager::retargetSpring(Id id, float target) {
  auto it = std::ranges::find(m_animations, id, &Entry::id);
  if (it == m_animations.end() || !it->animation.retargetSpring(target, Animation::Clock::now())) {
    return false;
  }
  if (it->respectMotionEnabled && !MotionService::instance().enabled()) {
    snapToEnd(it->animation);
  }
  return true;
}

void AnimationManager::cancel(Id id) {
  std::erase_if(m_animations, [id](const Entry& e) { return e.id == id; });
}

void AnimationManager::cancelAll() { m_animations.clear(); }

void AnimationManager::reduceMotion() {
  for (auto& entry : m_animations) {
    if (!entry.respectMotionEnabled || entry.animation.finished) {
      continue;
    }

    snapToEnd(entry.animation);
  }
}

void AnimationManager::cancelForOwner(const void* owner) {
  if (owner == nullptr) {
    return;
  }
  std::erase_if(m_animations, [owner](const Entry& e) { return e.owner == owner; });
}

void AnimationManager::tick(float /*deltaMs*/) {
  bool hasCompletions = false;

  const auto now = std::chrono::steady_clock::now();

  for (auto& entry : m_animations) {
    auto& anim = entry.animation;
    if (anim.finished) {
      continue;
    }

    // Progress from wall time so a fixed duration stays correct when the compositor
    // delivers sparse `wl_surface.frame` callbacks (common right after cold boot).
    const float value = anim.advance(now);

    if (anim.setter) {
      anim.setter(value);
    }

    hasCompletions |= anim.finished && static_cast<bool>(anim.onComplete);
  }

  // A completion can cancel another owner or append animations. Keep callbacks cancellable until invoked.
  if (hasCompletions) {
    for (;;) {
      auto it = std::ranges::find_if(m_animations, [](const Entry& entry) {
        return entry.animation.finished && entry.animation.onComplete;
      });
      if (it == m_animations.end()) {
        break;
      }
      auto callback = std::exchange(it->animation.onComplete, nullptr);
      callback();
    }
  }
  std::erase_if(m_animations, [](const Entry& e) { return e.animation.finished; });
}

bool AnimationManager::hasActive() const { return !m_animations.empty(); }
