#include "app/settings_launcher.h"

#include "core/log.h"
#include "system/process/process.h"

#include <cerrno>
#include <csignal>
#include <poll.h>
#include <string>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>

namespace {
  constexpr Logger kLog("settings-launcher");

  int pidfdOpen(pid_t pid) { return static_cast<int>(::syscall(SYS_pidfd_open, pid, 0U)); }

  int pidfdSendSignal(int pidfd, int sig) {
    return static_cast<int>(::syscall(SYS_pidfd_send_signal, pidfd, sig, nullptr, 0U));
  }
} // namespace

SettingsLauncher::~SettingsLauncher() { clear(); }

void SettingsLauncher::clear() {
  if (m_pidfd >= 0) {
    ::close(m_pidfd);
    m_pidfd = -1;
  }
  m_lastPage.clear();
}

bool SettingsLauncher::isRunning() {
  if (m_pidfd < 0) {
    return false;
  }
  pollfd pfd{.fd = m_pidfd, .events = POLLIN, .revents = 0};
  const int rc = ::poll(&pfd, 1, 0);
  if (rc == 0) {
    return true;
  }
  if (rc < 0 && errno == EINTR) {
    return true;
  }
  clear();
  return false;
}

void SettingsLauncher::open(std::string_view page) {
  if (isRunning()) {
    if (page.empty() || page == m_lastPage) {
      return;
    }
    close();
  }
  std::vector<std::string> args{process::resolveSiblingExecutable("pollen-settings")};
  if (!page.empty()) {
    args.emplace_back("--page");
    args.emplace_back(page);
  }
  const auto pid = process::launchDetachedTracked(args);
  if (!pid || *pid <= 0) {
    kLog.warn("failed to launch pollen-settings");
    return;
  }
  const int fd = pidfdOpen(static_cast<pid_t>(*pid));
  if (fd < 0) {
    kLog.warn("pidfd_open failed for pollen-settings pid {}", *pid);
    return;
  }
  m_pidfd = fd;
  m_lastPage.assign(page);
}

void SettingsLauncher::close() {
  if (!isRunning()) {
    return;
  }
  if (pidfdSendSignal(m_pidfd, SIGTERM) < 0 && errno != ESRCH) {
    kLog.warn("failed to signal pollen-settings: errno={}", errno);
  }
  clear();
}

void SettingsLauncher::toggle(std::string_view page) {
  if (isRunning()) {
    close();
  } else {
    open(page);
  }
}
