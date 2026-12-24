#include "config/file_lock.h"

#include "core/log.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <thread>
#include <unistd.h>

namespace {
  constexpr Logger kLog("lock");
  constexpr auto kRetryInterval = std::chrono::milliseconds(20);
} // namespace

// The file stays in place: unlinking it would let two later processes lock different inodes.
FileLock::~FileLock() {
  if (m_fd >= 0) {
    ::close(m_fd);
  }
}

bool FileLock::acquire(const std::string& path, std::chrono::milliseconds wait) {
  if (m_fd >= 0) {
    return true;
  }

  const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
  if (fd < 0) {
    kLog.warn("could not open lock file {}: {}; continuing without it", path, std::strerror(errno));
    return true;
  }

  const auto deadline = std::chrono::steady_clock::now() + wait;
  while (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
    if (errno != EWOULDBLOCK) {
      kLog.warn("could not lock {}: {}; continuing without it", path, std::strerror(errno));
      ::close(fd);
      return true;
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      ::close(fd);
      return false;
    }
    std::this_thread::sleep_for(kRetryInterval);
  }

  m_fd = fd;
  return true;
}
