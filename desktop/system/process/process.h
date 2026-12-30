#pragma once

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <vector>

namespace process {

  struct [[nodiscard]] RunResult {
    int exitCode = -1;
    std::string out;
    std::string err;
    bool timedOut = false;
    bool outTruncated = false;
    bool errTruncated = false;

    operator bool() const { return exitCode == 0 && !timedOut; }
  };

  struct EnvOverride {
    std::string name;
    std::optional<std::string> value;
  };

  using OutputCallback = std::function<void(std::string_view chunk)>;
  using ExitCallback = std::function<void(RunResult result)>;

  struct RunCallbacks {
    OutputCallback stdOut;
    OutputCallback stdErr;
    ExitCallback onExit;
  };

  struct RunOptions {
    std::optional<std::chrono::milliseconds> timeout;
    std::size_t maxOutputBytes = std::numeric_limits<std::size_t>::max();
    // When set, the run is cancellable: once the flag turns true the child's
    // process group is terminated and the call returns. Lets a streaming, never-
    // exiting process (e.g. `evtest`) be stopped on reload/teardown.
    std::shared_ptr<std::atomic<bool>> cancel;
    // Child-only environment changes. `nullopt` unsets the variable.
    std::vector<EnvOverride> env;
    // When set, becomes the child's stdin, followed by EOF. It is written in full
    // before the child starts, so it must fit in a pipe buffer (64 KiB on Linux);
    // larger input fails the run. Otherwise the child inherits our stdin.
    std::optional<std::string> stdinData;
    // Runs on the waiting thread while the direct child is still unreaped. The PID
    // is safe to signal only inside the callback. Never store it or reap the child.
    std::function<void(pid_t)> onRunning;
    // Keep a helper's subprocesses cancellable as one group. A timeout or cancel flag takes precedence.
    bool inheritProcessGroup = false;
  };

  bool commandExists(const char* name);
  std::string resolveSiblingExecutable(std::string_view name);

  // Prefer run0 over pkexec: pkexec often stays on PATH without the setuid wrapper (e.g. NixOS).
  std::optional<std::string> resolvePrivilegeEscalator();

  // Shell string: runs fully detached (double-fork + setsid) so the child is not a direct
  // subprocess of pollen-desktop (hooks, idle commands, launcher parity).
  [[nodiscard]] bool runAsync(const std::string& command, const std::vector<EnvOverride>& env = {});
  // Shell string: runs on a worker thread, captures stdout/stderr, and invokes callbacks from
  // that worker. Output chunk views are valid only for the callback call.
  [[nodiscard]] bool runAsync(const std::string& command, RunCallbacks callbacks, RunOptions options = {});
  RunResult runSync(const std::string& command);
  // Interruptible shell run: honors options.timeout and options.cancel, killing the
  // child's process group when either fires (used for template hooks so a hung hook
  // cannot block teardown).
  RunResult runSync(const std::string& command, const RunOptions& options);

  // Arg vector: direct execvp; same detach semantics as runAsync(string). When activationToken is
  // non-empty, the grandchild sets XDG_ACTIVATION_TOKEN and DESKTOP_STARTUP_ID (launcher).
  [[nodiscard]] bool runAsync(
      const std::vector<std::string>& args, const std::string& activationToken = {}, const std::string& workingDir = {},
      const std::vector<EnvOverride>& env = {}
  );
  // Arg vector: runs on a worker thread, captures stdout/stderr, and invokes callbacks from that
  // worker. Output chunk views are valid only for the callback call.
  [[nodiscard]] bool runAsync(const std::vector<std::string>& args, RunCallbacks callbacks, RunOptions options = {});
  [[nodiscard]] bool runAsync(std::initializer_list<const char*> args);
  [[nodiscard]] bool runAsync(std::initializer_list<const char*> args, RunCallbacks callbacks, RunOptions options = {});
  RunResult runSync(const std::vector<std::string>& args);
  // Streams chunks on the calling thread. Only async runs use onExit.
  RunResult
  runSync(const std::vector<std::string>& args, const RunOptions& options, const RunCallbacks& callbacks = {});
  RunResult runSync(std::initializer_list<const char*> args);
  RunResult runSyncWithTimeout(const std::vector<std::string>& args, std::chrono::milliseconds timeout);
  RunResult runSyncWithTimeout(std::initializer_list<const char*> args, std::chrono::milliseconds timeout);
  RunResult runSyncWithTimeoutAndOutputLimit(
      const std::vector<std::string>& args, std::chrono::milliseconds timeout, std::size_t maxOutputBytes
  );
  bool commandLineMatchesAll(const std::vector<std::string>& needles);
  bool desktopPortalAvailable();
  bool flatpakAppInstalled(std::string_view appId);

  // User applications outlive Desktop. Returns the actual application pid for callers that track it.
  [[nodiscard]] std::optional<pid_t> launchApplication(
      const std::vector<std::string>& args, const std::string& activationToken = {}, const std::string& workingDir = {},
      const std::vector<EnvOverride>& env = {}
  );
  [[nodiscard]] bool launchApplicationCommand(const std::string& command);

  [[nodiscard]] bool launchFirstAvailable(std::initializer_list<std::initializer_list<const char*>> commandVariants);

  // True when a /proc/<pid>/cgroup dump places the process inside the systemd user manager
  // (user@<uid>.service) rather than a login session scope. Exposed for testing.
  bool cgroupIndicatesSystemdUserManager(std::string_view cgroupFileContents, unsigned int uid);
  // Whether this process itself is managed by the systemd user manager, i.e. started as a user
  // unit (uwsm, a home-manager/NixOS service) rather than as a child of a login session scope.
  bool runningUnderSystemdUserManager();
  [[nodiscard]] bool runAsyncAsSystemdService(
      const std::vector<std::string>& args, const std::string& appName, const std::string& activationToken = {},
      const std::string& workingDir = {}, const std::vector<EnvOverride>& env = {}
  );
  // Send READY=1 to the systemd notification socket. An empty socket path is a no-op.
  [[nodiscard]] bool notifyServiceReady(std::string_view socketPath);
  // True only for the process systemd started directly.
  [[nodiscard]] bool isDirectSystemdService(pid_t currentPid, const char* systemdExecPid);
} // namespace process
