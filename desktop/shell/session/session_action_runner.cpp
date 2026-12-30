#include "shell/session/session_action_runner.h"

#include "core/log.h"
#include "system/process/process.h"
#include "umbriel/desktop_state.h"
#include "util/string_utils.h"

#include <cstdlib>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog("session");
  const char* valueOrUnset(const char* value) { return value != nullptr && value[0] != '\0' ? value : "<unset>"; }

  void logActionContext(std::string_view action) {
    kLog.info(
        "{} requested: compositor=Umbriel xdg_session_id={} user={}", action,
        valueOrUnset(std::getenv("XDG_SESSION_ID")), valueOrUnset(std::getenv("USER"))
    );
  }

  std::string commandLabel(const std::vector<std::string>& args) {
    std::string label;
    for (const std::string& arg : args) {
      if (arg.empty()) {
        continue;
      }
      if (!label.empty()) {
        label += ' ';
      }
      label += arg;
    }
    return label.empty() ? "<empty>" : label;
  }

  const std::vector<std::vector<std::string>>& suspendCommandVariants() {
    static const std::vector<std::vector<std::string>> variants = {
        {"systemctl", "suspend"},
        {"loginctl", "suspend"},
        {"pm-suspend"},
        {"zzz"},
        {"pkexec", "pm-suspend"},
        {"run0", "pm-suspend"},
        {"pkexec", "sh", "-c", "echo mem > /sys/power/state"},
        {"run0", "sh", "-c", "echo mem > /sys/power/state"},
        {"sudo", "-n", "pm-suspend"},
        {"sudo", "-n", "zzz"},
        {"sudo", "-n", "sh", "-c", "echo mem > /sys/power/state"},
    };
    return variants;
  }

  const std::vector<std::vector<std::string>>& rebootCommandVariants() {
    static const std::vector<std::vector<std::string>> variants = {
        {"systemctl", "reboot"}, {"loginctl", "reboot"}, {"reboot"},         {"/sbin/reboot"},
        {"/usr/sbin/reboot"},    {"pkexec", "reboot"},   {"run0", "reboot"}, {"sudo", "-n", "reboot"},
    };
    return variants;
  }

  const std::vector<std::vector<std::string>>& rebootUefiCommandVariants() {
    static const std::vector<std::vector<std::string>> variants = {
        {"systemctl", "reboot", "--firmware-setup"},
    };
    return variants;
  }

  const std::vector<std::vector<std::string>>& shutdownCommandVariants() {
    static const std::vector<std::vector<std::string>> variants = {
        {"systemctl", "poweroff"}, {"loginctl", "poweroff"}, {"poweroff"},         {"/sbin/poweroff"},
        {"/usr/sbin/poweroff"},    {"pkexec", "poweroff"},   {"run0", "poweroff"}, {"sudo", "-n", "poweroff"},
    };
    return variants;
  }

  [[nodiscard]] bool runPowerActionResolved(
      std::string_view action, const std::optional<std::string>& commandOverride,
      const std::vector<std::vector<std::string>>& commands, std::optional<std::size_t>& cacheIdx,
      process::ExitCallback onExit = {}
  ) {
    const auto launch = [&onExit](const auto& command) {
      if (onExit) {
        return process::runAsync(command, process::RunCallbacks{.onExit = onExit}, {.maxOutputBytes = 4096});
      }
      return process::runAsync(command);
    };
    if (commandOverride) {
      return launch(*commandOverride);
    }

    bool attempted = false;
    const std::size_t start = cacheIdx.value_or(0) % commands.size();
    for (std::size_t offset = 0; offset < commands.size(); ++offset) {
      const std::size_t idx = (start + offset) % commands.size();
      const auto& command = commands[idx];
      if (command.empty() || command.front().empty()) {
        continue;
      }

      const char* executable = command.front().c_str();
      if (!process::commandExists(executable)) {
        kLog.debug("{}: {} not found", action, executable);
        continue;
      }

      attempted = true;
      const std::string label = commandLabel(command);
      if (launch(command)) {
        kLog.info("{}: {} launched", action, label);
        cacheIdx = idx;
        return true;
      }
      kLog.warn("{}: {} failed to launch", action, label);
    }

    if (!attempted) {
      kLog.warn("{}: no supported command found", action);
    } else {
      kLog.warn("{}: all command methods failed", action);
    }
    cacheIdx.reset();
    return false;
  }

  // `systemctl reboot --firmware-setup` needs systemd and a UEFI boot.
  bool rebootUefiSupported() {
    std::error_code ec;
    return std::filesystem::is_directory("/sys/firmware/efi", ec) && process::commandExists("systemctl");
  }

  void runPowerAction(std::function<bool()> hook, std::function<bool()> action, std::string_view actionName) {
    std::thread([hook = std::move(hook), action = std::move(action), actionName = std::string(actionName)] mutable {
      // A failing hook (e.g. killing an app that isn't running) must not block the action.
      if (hook && !hook()) {
        kLog.warn("{}: a configured hook failed, continuing", actionName);
      }
      if (!action()) {
        kLog.warn("{} failed after hooks completed", actionName);
      }
    }).detach();
  }

  void runShellCommand(std::function<bool()> hook, std::string command, std::string_view actionName) {
    std::thread([hook = std::move(hook), command = std::move(command), actionName = std::string(actionName)] mutable {
      if (hook && !hook()) {
        kLog.warn("{}: a configured hook failed, continuing", actionName);
      }
      if (!process::launchApplicationCommand(command)) {
        kLog.warn("{}: command failed", actionName);
      }
    }).detach();
  }

} // namespace

SessionActionRunner::SessionActionRunner(umbriel::DesktopState& platform, SessionActionHooks hooks)
    : m_platform(platform), m_hooks(std::move(hooks)) {}

void SessionActionRunner::setHooks(SessionActionHooks hooks) { m_hooks = std::move(hooks); }

void SessionActionRunner::setPowerConfig(const ShellSessionConfig::ShellSessionPowerConfig& power) {
  std::scoped_lock lock(m_powerMutex);
  m_suspendCommandOverride = power.suspend;
  m_rebootCommandOverride = power.reboot;
  m_shutdownCommandOverride = power.shutdown;
  m_cachedSuspendAutoStartIdx.reset();
  m_cachedRebootAutoStartIdx.reset();
  m_cachedRebootUefiAutoStartIdx.reset();
  m_cachedShutdownAutoStartIdx.reset();
}

void SessionActionRunner::invoke(const SessionPanelActionConfig& cfg) const {
  if (cfg.command.has_value() && !StringUtils::trim(*cfg.command).empty()) {
    runShellCommand(hookFor(cfg.action), StringUtils::trim(*cfg.command), cfg.action);
    return;
  }

  if (cfg.action == "command") {
    kLog.warn("session panel: custom action missing command");
    return;
  }

  if (cfg.action == "logout") {
    runPowerAction(m_hooks.onLogout, [platform = &m_platform] { return platform->requestSessionExit(); }, "logout");
    return;
  }
  if (cfg.action == "suspend") {
    requestSuspendDetached();
    return;
  }
  if (cfg.action == "lock_and_suspend") {
    lockThenSuspendDetached();
    return;
  }
  if (cfg.action == "reboot") {
    runPowerAction(m_hooks.onReboot, [this] { return requestRebootDetached(); }, "reboot");
    return;
  }
  if (cfg.action == "reboot_uefi") {
    // Check before the rebooting hook runs so an unsupported system doesn't fire it for nothing.
    if (!rebootUefiSupported()) {
      kLog.error("reboot_uefi: requires systemd and a UEFI boot");
      return;
    }
    runPowerAction(m_hooks.onReboot, [this] { return requestRebootUefiDetached(); }, "reboot_uefi");
    return;
  }
  if (cfg.action == "shutdown") {
    runPowerAction(m_hooks.onShutdown, [this] { return requestShutdownDetached(); }, "shutdown");
    return;
  }
  if (cfg.action == "lock") {
    lock();
    return;
  }
}

std::function<bool()> SessionActionRunner::hookFor(std::string_view action) const {
  if (action == "logout") {
    return m_hooks.onLogout;
  }
  if (action == "reboot" || action == "reboot_uefi") {
    return m_hooks.onReboot;
  }
  if (action == "shutdown") {
    return m_hooks.onShutdown;
  }
  return {};
}

bool SessionActionRunner::lock() const { return m_hooks.onRequest && m_hooks.onRequest(SessionRequest::Lock); }

bool SessionActionRunner::requestSuspendDetached() const {
  return m_hooks.onRequest && m_hooks.onRequest(SessionRequest::Suspend);
}

bool SessionActionRunner::lockThenSuspendDetached() const {
  return m_hooks.onRequest && m_hooks.onRequest(SessionRequest::LockAndSuspend);
}

bool SessionActionRunner::launchSuspend(std::function<void(bool)> onExit) const {
  logActionContext("suspend");
  std::scoped_lock lock(m_powerMutex);
  return runPowerActionResolved(
      "suspend", m_suspendCommandOverride, suspendCommandVariants(), m_cachedSuspendAutoStartIdx,
      [done = std::move(onExit)](process::RunResult result) {
        if (!result) {
          kLog.warn("suspend command exited with code {}: {}", result.exitCode, result.err);
        }
        done(result);
      }
  );
}

bool SessionActionRunner::requestRebootDetached() const {
  logActionContext("reboot");
  std::scoped_lock lock(m_powerMutex);
  return runPowerActionResolved("reboot", m_rebootCommandOverride, rebootCommandVariants(), m_cachedRebootAutoStartIdx);
}

bool SessionActionRunner::requestRebootUefiDetached() const {
  logActionContext("reboot_uefi");
  std::scoped_lock lock(m_powerMutex);
  return runPowerActionResolved(
      "reboot_uefi", std::nullopt, rebootUefiCommandVariants(), m_cachedRebootUefiAutoStartIdx
  );
}

bool SessionActionRunner::requestShutdownDetached() const {
  logActionContext("shutdown");
  std::scoped_lock lock(m_powerMutex);
  return runPowerActionResolved(
      "shutdown", m_shutdownCommandOverride, shutdownCommandVariants(), m_cachedShutdownAutoStartIdx
  );
}
