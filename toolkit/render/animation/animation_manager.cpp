#include "render/animation/animation_manager.h"

#include "render/animation/motion_service.h"

#include <algorithm>
#include <chrono>
#include <utility>

AnimationManager::AnimationManager() { MotionService::instance().registerManager(this); }

AnimationManager::~AnimationManager() { MotionService::instance().unregisterManager(this); }

AnimationManager::Id AnimationManager::animate(
    float from, float to, float durationMs, Easing easing, std::function<void(float)> setter,
    std::function<void()> onComplete, const void* owner
) {
  return start({Animation::Timed{from, to, durationMs, easing}, std::move(setter), std::move(onComplete)}, owner);
}

AnimationManager::Id AnimationManager::animateTimer(
    float from, float to, float durationMs, Easing easing, std::function<void(float)> setter,
    std::function<void()> onComplete, const void* owner
) {
  return start(
      {Animation::Timed{from, to, durationMs, easing}, std::move(setter), std::move(onComplete)}, owner, false
  );
}

AnimationManager::Id AnimationManager::animateSpring(
    SpringState from, float to, SpringSpec spec, std::function<void(float)> setter, std::function<void()> onComplete,
    const void* owner
) {
  return start({Animation::Spring{from, to, spec}, std::move(setter), std::move(onComplete)}, owner);
}

AnimationManager::Id AnimationManager::animateSprings(
    SpringSpec spec, std::function<bool(const SpringStep&)> advance, std::function<void()> onComplete, const void* owner
) {
  return start({Animation::Group{spec, std::move(advance)}, {}, std::move(onComplete)}, owner);
}

AnimationManager::Id AnimationManager::start(Animation animation, const void* owner, bool respectMotion) {
  const auto& motion = MotionService::instance();
  if (respectMotion) {
    animation.speed = motion.speed();
  }
  if (respectMotion && !motion.enabled()) {
    animation.snapToEnd();
    if (!animation.onComplete) {
      return 0;
    }
  } else if (const auto* timed = std::get_if<Animation::Timed>(&animation.motion); timed && timed->durationMs <= 0) {
    animation.snapToEnd();
    if (animation.onComplete) {
      animation.onComplete();
    }
    return 0;
  }

  const Id id = m_nextId++;
  m_animations.push_back({id, owner, respectMotion, std::move(animation)});
  return id;
}

bool AnimationManager::retargetSpring(Id id, float target) {
  if (!id) {
    return false;
  }
  auto it = std::ranges::find(m_animations, id, &Entry::id);
  return it != m_animations.end() && it->animation.retargetSpring(target, Animation::Clock::now());
}

void AnimationManager::cancel(Id id) {
  std::erase_if(m_animations, [id](const Entry& e) { return e.id == id; });
}

void AnimationManager::cancelAll() { m_animations.clear(); }

void AnimationManager::reduceMotion() {
  for (auto& entry : m_animations) {
    if (entry.respectMotionEnabled && entry.animation.phase == Animation::Phase::Running) {
      entry.animation.snapToEnd();
    }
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
    anim.advance(now);
    hasCompletions |= anim.phase == Animation::Phase::Finished && static_cast<bool>(anim.onComplete);
  }

  // A completion can cancel another owner or append animations. Keep callbacks cancellable until invoked.
  if (hasCompletions) {
    for (;;) {
      auto it = std::ranges::find_if(m_animations, [](const Entry& entry) {
        return entry.animation.phase == Animation::Phase::Finished && entry.animation.onComplete;
      });
      if (it == m_animations.end()) {
        break;
      }
      auto callback = std::exchange(it->animation.onComplete, nullptr);
      callback();
    }
  }
  std::erase_if(m_animations, [](const Entry& e) { return e.animation.phase == Animation::Phase::Finished; });
}

bool AnimationManager::hasActive() const { return !m_animations.empty(); }
