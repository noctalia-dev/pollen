#include "manager/terminal.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <glib.h>
#include <glib/gstdio.h>
#include <initializer_list>
#include <linux/kd.h>
#include <linux/vt.h>
#include <poll.h>
#include <print>
#include <sstream>
#include <string_view>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace greeter::manager {
  namespace {
    int openTerminal(int number, int flags = 0) {
      // A hung-up controlling terminal invalidates old descriptors on logout.
      return ::open(("/dev/tty" + std::to_string(number)).c_str(), O_RDWR | O_CLOEXEC | O_NOCTTY | flags);
    }

    void consoleWrite(int fd, std::string_view sequence) {
      // Stopped terminal output must never block session startup or recovery.
      if (::write(fd, sequence.data(), sequence.size()) != static_cast<ssize_t>(sequence.size())) {
        std::fputs("pollen-login: could not update the console display\n", stderr);
      }
    }

    bool available(int fd, bool reused) {
      vt_mode mode{};
      int display = 0;
      return ::ioctl(fd, VT_GETMODE, &mode) == 0
          // A seat service may keep handling VT switches after the previous session has ended.
          && (mode.mode == VT_AUTO || (reused && mode.mode == VT_PROCESS))
          && ::ioctl(fd, KDGETMODE, &display) == 0
          && display == KD_TEXT;
    }

    // TIOCGSID reports ENOTTY for another process's controlling terminal.
    // VT_GETSTATE only has occupancy bits for tty1 through tty15.
    bool occupied(std::initializer_list<dev_t> terminals) {
      g_autoptr(GDir) processes = g_dir_open("/proc", 0, nullptr);
      if (!processes) {
        return true;
      }
      while (const char* entry = g_dir_read_name(processes)) {
        if (!g_ascii_isdigit(*entry)) {
          continue;
        }
        g_autofree char* stat = nullptr;
        g_autoptr(GError) error = nullptr;
        if (!g_file_get_contents((std::string("/proc/") + entry + "/stat").c_str(), &stat, nullptr, &error)) {
          if (g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
            continue;
          }
          return true;
        }
        const char* end = std::strrchr(stat, ')');
        char state{};
        int parent{}, group{}, session{}, tty{};
        if (!end
            || !(std::istringstream(end + 1) >> state >> parent >> group >> session >> tty)
            || std::ranges::contains(terminals, static_cast<dev_t>(tty))) {
          return true;
        }
      }
      return false;
    }

    enum class Activation { Busy, Ready, Failed };

    Activation activateLogin(int from, int watch, bool reserved, const volatile sig_atomic_t* cancelled = nullptr) {
      g_autofd int login = openTerminal(kVT);
      g_autofd int current = openTerminal(from);
      struct stat source{}, target{};
      if (login < 0 || current < 0 || ::fstat(current, &source) != 0 || ::fstat(login, &target) != 0) {
        return Activation::Failed;
      }
      // seatd may retain VT_PROCESS on our text terminals after a session ends.
      pollfd event{watch, POLLPRI, 0};
      if (!available(login, true)
          || (from != kVT && !available(current, reserved))
          || occupied({source.st_rdev, target.st_rdev})
          || (cancelled && *cancelled)
          || ::poll(&event, 1, 0) != 0
          || activeTerminal() != from) {
        return Activation::Busy;
      }
      return from == kVT || ::ioctl(login, VT_ACTIVATE, kVT) == 0 ? Activation::Ready : Activation::Failed;
    }
  } // namespace

  int activeTerminal() {
    g_autofd int fd = openTerminal(0);
    vt_stat state{};
    return fd >= 0 && ::ioctl(fd, VT_GETSTATE, &state) == 0 ? state.v_active : -1;
  }

  bool Terminal::start(int watch, const volatile sig_atomic_t& cancelled) {
    char active[32];
    if (::pread(watch, active, sizeof(active), 0) <= 0) {
      return false;
    }
    const int initial = activeTerminal();
    if (initial < 1) {
      return false;
    }
    // A manual switch cancels automatic activation, including a round trip
    // while we were checking for an occupied recovery console.
    pollfd event{watch, POLLPRI, 0};
    bool automatic = initial != kVT;
    while (!cancelled) {
      const int vt = activeTerminal();
      if (vt < 1) {
        return false;
      }
      if (vt == kVT || (automatic && vt == initial)) {
        const auto result = activateLogin(vt, watch, false, &cancelled);
        if (result != Activation::Busy) {
          return result == Activation::Ready;
        }
      }
      // A getty can release a VT without switching, so recheck busy consoles.
      const int status = ::poll(&event, 1, 1000);
      if (status < 0 || (status > 0 && ::pread(watch, active, sizeof(active), 0) <= 0)) {
        return false;
      }
      if (status > 0) {
        automatic = false;
      }
    }
    return false;
  }

  bool Terminal::claim(int vt) {
    const auto failed = [vt](const char* operation) {
      std::println(stderr, "pollen-login: tty{}: {}: {}", vt, operation, std::strerror(errno));
      return false;
    };
    g_autofd int fd = openTerminal(vt, O_NONBLOCK);
    if (fd < 0) {
      return failed("cannot open terminal");
    }
    if (::setsid() < 0) {
      return failed("cannot create session");
    }
    const int active = activeTerminal();
    if (active < 0) {
      return failed("cannot query active terminal");
    }
    if (active != vt) {
      std::println(stderr, "pollen-login: cannot claim tty{} while tty{} is active", vt, active);
      return false;
    }
    if (::ioctl(fd, TIOCSCTTY, 0) < 0) {
      return failed("cannot acquire controlling terminal");
    }
    // Both VTs can briefly return to text mode on supervisor loss. Clear only
    // our controlling terminal, without erasing scrollback or resetting input.
    consoleWrite(fd, "\033[0;40m\033[H\033[2J\033[?25l\033[0m");
    if (::fcntl(fd, F_SETFL, 0) < 0) {
      return failed("cannot restore blocking mode");
    }
    if (fd == STDIN_FILENO) {
      fd = -1;
      if (::fcntl(STDIN_FILENO, F_SETFD, 0) < 0) {
        return failed("cannot clear close-on-exec on standard input");
      }
    } else if (::dup2(fd, STDIN_FILENO) < 0) {
      return failed("cannot attach terminal to standard input");
    }
    return true;
  }

  void Terminal::restoreCursor(int vt) {
    g_autofd int fd = openTerminal(vt, O_NONBLOCK);
    struct stat info{};
    if (fd >= 0 && available(fd, true) && ::fstat(fd, &info) == 0 && !occupied({info.st_rdev})) {
      consoleWrite(fd, "\033[?25h");
    }
  }

  void Terminal::release(int vt, int watch) {
    // seatd restores text mode asynchronously after the compositor disconnects.
    // Only return from this session's desktop VT, and abandon a manual switch.
    pollfd event{watch, POLLPRI, 0};
    for (int i = 0; i < 50 && activeTerminal() == vt; ++i) {
      if (activateLogin(vt, watch, true) != Activation::Busy || ::poll(&event, 1, 10) != 0) {
        break;
      }
    }
    restoreCursor(vt);
  }

  Terminal::~Terminal() {
    if (m_fd >= 0) {
      ::close(m_fd);
    }
  }

  bool Terminal::reserve(int previous) {
    g_autofd int console = openTerminal(0);
    if (console < 0 || m_fd >= 0) {
      return false;
    }
    // VT_OPENQRY can offer a VT still managed by seatd after a crash. Keep
    // rejected terminals open during the search so it offers the next one.
    std::array<int, MAX_NR_CONSOLES> skipped{};
    std::size_t count = 0;
    while (count < skipped.size()) {
      int number{};
      if (::ioctl(console, VT_OPENQRY, &number) != 0 || number < 1 || number > MAX_NR_CONSOLES) {
        break;
      }
      const int fd = openTerminal(number);
      if (fd < 0) {
        break;
      }
      if (number != kVT && available(fd, number == previous) && ::flock(fd, LOCK_EX | LOCK_NB) == 0) {
        m_fd = fd;
        m_number = number;
        break;
      }
      skipped[count++] = fd;
    }
    for (std::size_t i = 0; i < count; ++i) {
      ::close(skipped[i]);
    }
    return m_fd >= 0;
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
