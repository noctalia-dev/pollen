#include "manager/terminal.h"

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace greeter::manager {
  namespace {
    int openTerminal(int number) {
      // A hung-up controlling terminal invalidates old descriptors on logout.
      return ::open(("/dev/tty" + std::to_string(number)).c_str(), O_RDWR | O_CLOEXEC | O_NOCTTY);
    }

    bool available(int fd, bool reused) {
      pid_t owner{};
      vt_mode mode{};
      int display = 0;
      return ::ioctl(fd, TIOCGSID, &owner) < 0
          && errno == ENOTTY
          && ::ioctl(fd, VT_GETMODE, &mode) == 0
          // A seat service may keep handling VT switches after the previous session has ended.
          && (mode.mode == VT_AUTO || (reused && mode.mode == VT_PROCESS))
          && ::ioctl(fd, KDGETMODE, &display) == 0
          && display == KD_TEXT;
    }
  } // namespace

  int activeTerminal() {
    g_autofd int fd = openTerminal(0);
    vt_stat state{};
    return fd >= 0 && ::ioctl(fd, VT_GETSTATE, &state) == 0 ? state.v_active : -1;
  }

  Terminal::~Terminal() {
    if (m_fd >= 0) {
      ::close(m_fd);
    }
  }

  bool Terminal::reserve(int previous) {
    g_autofd int console = openTerminal(0);
    if (console < 0
        || ::ioctl(console, VT_OPENQRY, &m_number) != 0
        || m_number < 1
        || m_number > MAX_NR_CONSOLES
        || m_number == kVT) {
      return false;
    }
    m_fd = openTerminal(m_number);
    return m_fd >= 0 && ::flock(m_fd, LOCK_EX | LOCK_NB) == 0 && available(m_fd, m_number == previous);
  }

  void Terminal::restore(int vt) {
    g_autofd int fd = openTerminal(vt);
    vt_mode mode{};
    pid_t owner{};
    if (fd >= 0
        && ::ioctl(fd, TIOCGSID, &owner) < 0
        && errno == ENOTTY
        && ::ioctl(fd, VT_GETMODE, &mode) == 0
        && mode.mode == VT_AUTO
        && ::ioctl(fd, KDSETMODE, KD_TEXT) != 0) {
      std::fputs("pollen-login: could not restore text mode\n", stderr);
    }
  }

  bool Terminal::activate(int from, int to) {
    if (activeTerminal() != from) {
      return false;
    }
    if (from == to) {
      return true;
    }
    g_autofd int fd = openTerminal(to);
    if (fd < 0 || !available(fd, true) || ::ioctl(fd, KDSETMODE, KD_GRAPHICS) != 0) {
      std::fputs("pollen-login: incoming terminal unavailable\n", stderr);
      return false;
    }
    // Never use VT_WAITACTIVE here. A stalled release must not hang the manager.
    if (activeTerminal() == from && ::ioctl(fd, VT_ACTIVATE, to) == 0) {
      for (int i = 0; i < 200; ++i) {
        const int active = activeTerminal();
        if (active == to) {
          return true;
        }
        if (active != from) {
          break;
        }
        ::usleep(10000);
      }
    }
    std::fputs("pollen-login: terminal switch did not complete\n", stderr);
    restore(to);
    return false;
  }
} // namespace greeter::manager
