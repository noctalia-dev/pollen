#pragma once

#include <sys/syscall.h>
#include <unistd.h>

namespace process {
  // Pin a process identity across asynchronous waits, even if its PID gets reused.
  inline int openPidFd(pid_t pid) { return static_cast<int>(::syscall(SYS_pidfd_open, pid, 0U)); }

  inline int signalPidFd(int fd, int signal) {
    return static_cast<int>(::syscall(SYS_pidfd_send_signal, fd, signal, nullptr, 0U));
  }
} // namespace process
