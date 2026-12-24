#pragma once

#include <chrono>
#include <string>

// Exclusive ownership between processes, backed by flock(2). The kernel releases it when the holder dies, so a
// crash never leaves a stale lock behind.
class FileLock {
public:
  FileLock() = default;
  ~FileLock();

  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;

  // Returns false only when someone else still holds the lock after `wait`. A lock file that cannot be used is
  // logged and counts as acquired, so an odd filesystem never keeps the desktop from working.
  bool acquire(const std::string& path, std::chrono::milliseconds wait = {});

private:
  int m_fd = -1;
};
