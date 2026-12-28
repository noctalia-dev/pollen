#include "scripting/plugin_source_locks.h"

#include <string>
#include <unordered_map>
#include <utility>

namespace scripting::plugin_source_locks {

  namespace {
    std::mutex gLocksMutex;
    struct Source {
      std::shared_ptr<std::recursive_mutex> mutex = std::make_shared<std::recursive_mutex>();
      std::shared_ptr<void> generation = std::make_shared<int>();
    };
    std::unordered_map<std::string, Source> gLocks;

    std::shared_ptr<std::recursive_mutex> mutexFor(std::string_view name) {
      std::scoped_lock guard(gLocksMutex);
      return gLocks[std::string(name)].mutex;
    }
  } // namespace

  SourceLock::SourceLock(std::shared_ptr<std::recursive_mutex> mutex, bool wait)
      : m_mutex(std::move(mutex)), m_lock(*m_mutex, std::defer_lock) {
    if (wait) {
      m_lock.lock();
    } else {
      (void)m_lock.try_lock();
    }
  }

  SourceLock acquire(std::string_view sourceName) { return SourceLock(mutexFor(sourceName)); }

  std::optional<SourceLock> tryAcquire(std::string_view sourceName) {
    SourceLock lock(mutexFor(sourceName), false);
    if (!lock.ownsLock()) {
      return std::nullopt;
    }
    return lock;
  }

  std::weak_ptr<void> generation(std::string_view sourceName) {
    std::scoped_lock guard(gLocksMutex);
    return gLocks[std::string(sourceName)].generation;
  }

  void retire(std::string_view sourceName) {
    std::scoped_lock guard(gLocksMutex);
    gLocks[std::string(sourceName)].generation = std::make_shared<int>();
  }

} // namespace scripting::plugin_source_locks
