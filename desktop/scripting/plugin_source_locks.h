#pragma once

#include <memory>
#include <mutex>
#include <optional>
#include <string_view>

namespace scripting::plugin_source_locks {

  class SourceLock {
  public:
    explicit SourceLock(std::shared_ptr<std::recursive_mutex> mutex, bool wait = true);
    bool ownsLock() const { return m_lock.owns_lock(); }
    SourceLock(SourceLock&&) noexcept = default;
    SourceLock& operator=(SourceLock&&) noexcept = delete;

    SourceLock(const SourceLock&) = delete;
    SourceLock& operator=(const SourceLock&) = delete;

  private:
    std::shared_ptr<std::recursive_mutex> m_mutex;
    std::unique_lock<std::recursive_mutex> m_lock;
  };

  [[nodiscard]] SourceLock acquire(std::string_view sourceName);
  [[nodiscard]] std::optional<SourceLock> tryAcquire(std::string_view sourceName);
  // A queued writer must not recreate a retired cache after it finally gets the lock.
  [[nodiscard]] std::weak_ptr<void> generation(std::string_view sourceName);
  void retire(std::string_view sourceName);

} // namespace scripting::plugin_source_locks
