#include "app/settings_launcher.h"

#include "config/config_service.h"
#include "core/log.h"
#include "system/process/process.h"
#include "util/file_utils.h"

#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <poll.h>
#include <string>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>

namespace {
  constexpr Logger kLog("settings-launcher");

  bool newProfile() {
    namespace fs = std::filesystem;
    for (const auto& dir : {FileUtils::configDir(), FileUtils::stateDir()}) {
      std::error_code error;
      if (dir.empty()) {
        return false;
      }
      fs::directory_iterator it(dir, error);
      if (error == std::errc::no_such_file_or_directory) {
        continue;
      }
      for (; !error && it != fs::directory_iterator{}; it.increment(error)) {
        if (it->path().extension() == ".toml") {
          return false;
        }
      }
      if (error) {
        return false;
      }
    }
    return true;
  }

  int pidfdOpen(pid_t pid) { return static_cast<int>(::syscall(SYS_pidfd_open, pid, 0U)); }

  int pidfdSendSignal(int pidfd, int sig) {
    return static_cast<int>(::syscall(SYS_pidfd_send_signal, pidfd, sig, nullptr, 0U));
  }
} // namespace

// Login runs once, before the desktop creates its normal state files. A
// restart only consumes an outstanding invitation (test_session_welcome).
void SettingsLauncher::prepareWelcome(ConfigService& config) {
  if ((config.stateString("welcome", "status") == "later" || newProfile())
      && !config.setStateString("welcome", "status", "ready")) {
    kLog.warn("could not schedule first-login setup");
  }
}

void SettingsLauncher::openWelcome(ConfigService& config) {
  const char* session = std::getenv("XDG_SESSION_DESKTOP");
  if (!session || std::string_view(session) != "pollen" || config.stateString("welcome", "status") != "ready") {
    return;
  }
  if (!config.setStateString("welcome", "status", "later")) {
    kLog.warn("could not record first-login setup");
    return;
  }
  if (!process::launchDetachedTracked({process::resolveSiblingExecutable("pollen-settings"), "--welcome"}, {})) {
    kLog.warn("could not launch first-login setup");
  }
}

bool SettingsLauncher::dismissWelcome(ConfigService& config) { return config.clearStateOwner("welcome"); }

SettingsLauncher::~SettingsLauncher() { clear(); }

void SettingsLauncher::clear() {
  if (m_pidfd >= 0) {
    ::close(m_pidfd);
    m_pidfd = -1;
  }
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

void SettingsLauncher::open(std::string_view page, const std::string& activationToken) {
  const bool running = isRunning();
  std::vector<std::string> args{process::resolveSiblingExecutable("pollen-settings")};
  if (!page.empty()) {
    args.emplace_back("--page");
    args.emplace_back(page);
  }
  const auto pid = process::launchDetachedTracked(args, activationToken);
  if (!pid || *pid <= 0) {
    kLog.warn("failed to launch pollen-settings");
    return;
  }
  if (running) {
    return; // That launch only hands over to the window we already track, then exits.
  }
  const int fd = pidfdOpen(static_cast<pid_t>(*pid));
  if (fd < 0) {
    kLog.warn("pidfd_open failed for pollen-settings pid {}", *pid);
    return;
  }
  m_pidfd = fd;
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
