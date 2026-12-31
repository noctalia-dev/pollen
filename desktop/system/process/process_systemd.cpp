#include "core/log.h"
#include "system/process/application_scope.h"
#include "system/process/process.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <poll.h>
#include <sdbus-c++/sdbus-c++.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace {

  constexpr Logger kLog("process");
  constexpr auto kCompositor = "umbriel@pollen.service";
  constexpr auto kSession = "umbriel-session.target";

  const std::string& ownCgroup() {
    static const std::string contents = [] {
#ifdef __linux__
      std::ifstream file("/proc/self/cgroup");
      return std::string{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
#else
      return std::string{};
#endif
    }();
    return contents;
  }

  // Only alphanum, ':', '_' and '.' allowed in systemd unit names
  std::string escapeSystemdUnitName(const std::string& input) {
    std::string res;
    for (const char raw : input) {
      const auto c = static_cast<unsigned char>(raw);
      if ((c >= 'A' && c <= 'Z')
          || (c >= 'a' && c <= 'z')
          || (c >= '0' && c <= '9')
          || c == ':'
          || c == '_'
          || c == '.') {
        res += raw;
      } else {
        res += std::format("\\x{:02x}", c);
      }
    }
    return res;
  }

  bool startSystemdService(
      const std::vector<std::string>& args, const std::string& activationToken, const std::string& workingDir,
      const std::string& appName, const std::vector<process::EnvOverride>& env
  ) {
    std::vector<std::string> systemdArgs;
    systemdArgs.emplace_back("systemd-run");
    systemdArgs.emplace_back("--user");
    systemdArgs.emplace_back("--slice=app.slice");
    if (process::app_scope::inDesktopService()) {
      systemdArgs.push_back(std::format("--property=PartOf={}", kSession));
      systemdArgs.push_back(std::format("--property=BindsTo={}", kCompositor));
      systemdArgs.push_back(std::format("--property=After={}", kCompositor));
      systemdArgs.emplace_back("--property=TimeoutStopSec=5s");
    }
    // Only end the service when all subprocesses have exited. Otherwise, apps using a launcher
    // script, e.g. vscode, would end prematurely when the script exits, and the actual app process
    // is still running.
    systemdArgs.emplace_back("--property=ExitType=cgroup");
    // A child being selected by the OOM killer must not make systemd terminate every other
    // process in the app unit, such as unrelated shells and terminal multiplexer sessions.
    systemdArgs.emplace_back("--property=OOMPolicy=continue");

    // We launch the app as a systemd service instead of a scope so the user can:
    // 1. Place drop-in files in ~/.config/systemd/user/app-<desktop-id>@.service.d/ to set properties like resource
    // limits or env vars.
    // 2. See the app's output and exit code (if it fails) in `systemctl status`.
    if (!appName.empty()) {
      std::string uuid = StringUtils::generateUuid();
      std::erase(uuid, '-');
      if (!uuid.empty()) {
        systemdArgs.push_back(std::format("--unit=app-{}@{}.service", escapeSystemdUnitName(appName), uuid));
      }
    }
    if (!workingDir.empty()) {
      systemdArgs.push_back("--working-directory=" + workingDir);
    }

    process::RunOptions runOptions;
    runOptions.env = env;
    for (const auto& entry : env) {
      if (!std::getenv(entry.name.c_str())) {
        systemdArgs.emplace_back("-E");
        systemdArgs.push_back(entry.name);
      }
    }

    if (!activationToken.empty()) {
      systemdArgs.emplace_back("-E");
      systemdArgs.emplace_back("XDG_ACTIVATION_TOKEN");
      systemdArgs.emplace_back("-E");
      systemdArgs.emplace_back("DESKTOP_STARTUP_ID");
      runOptions.env.push_back({"XDG_ACTIVATION_TOKEN", activationToken});
      runOptions.env.push_back({"DESKTOP_STARTUP_ID", activationToken});
    }

    // App should inherit our environment.
    char** s = ::environ;
    for (; *s; s++) {
      char c = **s;
      if ((c < 'A' || c > 'Z') && (c < 'a' || c > 'z') && (c < '0' || c > '9') && c != '_') {
        continue;
      }
      std::string name{*s, std::string_view(*s).find('=')};
      systemdArgs.emplace_back("-E");
      systemdArgs.push_back(name);
    }

    systemdArgs.emplace_back("--");
    systemdArgs.insert(systemdArgs.end(), args.begin(), args.end());
    return process::runAsync(
        systemdArgs,
        process::RunCallbacks{
            .stdOut = [](std::string_view) {},
            .stdErr = [](std::string_view) {},
            .onExit =
                [](process::RunResult result) {
                  if (result.exitCode != 0) {
                    // We'd like to show a toast or notification here, but the callback is not on the UI thread, so
                    // unclear how to
                    kLog.error(
                        "startSystemdService: systemd-run failed with exit code {}: {}", result.exitCode, result.err
                    );
                  }
                }
        },
        runOptions
    );
  }

} // namespace

namespace process {

  bool cgroupIndicatesSystemdUserManager(std::string_view cgroupFileContents, unsigned int uid) {
    // Matches both the cgroup v2 "0::<path>" line and legacy v1 "<id>:<controller>:<path>" lines.
    return cgroupFileContents.contains(std::format("/user@{}.service/", uid));
  }

  bool runningUnderSystemdUserManager() {
    static const bool managed = cgroupIndicatesSystemdUserManager(ownCgroup(), ::getuid());
    return managed;
  }

  namespace app_scope {
    bool inDesktopService(std::string_view cgroup, unsigned int uid) {
      return std::ranges::any_of(StringUtils::split(cgroup, '\n'), [uid](std::string_view line) {
        return line.ends_with("/pollen-desktop.service") && cgroupIndicatesSystemdUserManager(line, uid);
      });
    }

    bool inDesktopService() {
      static const bool managed = inDesktopService(ownCgroup(), ::getuid());
      return managed;
    }

    bool start(pid_t pid) {
      using namespace std::chrono_literals;
      using Properties = std::vector<sdbus::Struct<std::string, sdbus::Variant>>;
      constexpr auto manager = "org.freedesktop.systemd1.Manager";
      constexpr auto timeout = 500ms;
      try {
        const auto unit = std::format("app-pollen-{}.scope", StringUtils::generateUuid());
        const Properties properties{
            {"Slice", sdbus::Variant{std::string("app.slice")}},
            {"PartOf", sdbus::Variant{std::vector<std::string>{kSession}}},
            {"BindsTo", sdbus::Variant{std::vector<std::string>{kCompositor}}},
            {"After", sdbus::Variant{std::vector<std::string>{kCompositor}}},
            {"TimeoutStopUSec", sdbus::Variant{std::uint64_t{5000000}}},
            {"CollectMode", sdbus::Variant{std::string("inactive-or-failed")}},
            {"PIDs", sdbus::Variant{std::vector<std::uint32_t>{static_cast<std::uint32_t>(pid)}}},
        };
        auto bus = sdbus::createSessionBusConnection();
        sdbus::ObjectPath job;
        std::string result;
        auto proxy = sdbus::createProxy(
            *bus, sdbus::ServiceName{"org.freedesktop.systemd1"}, sdbus::ObjectPath{"/org/freedesktop/systemd1"}
        );
        // StartTransientUnit only queues the move. Match this job even when other jobs
        // finish first (desktop-application-scope). A private connection avoids UI reentry.
        proxy->uponSignal("JobRemoved")
            .onInterface(manager)
            .call([&](std::uint32_t, const sdbus::ObjectPath& path, const std::string& name,
                      const std::string& status) {
              if (job == path && name == unit) {
                result = status;
              }
            });
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        proxy->callMethod("StartTransientUnit")
            .onInterface(manager)
            .withTimeout(timeout)
            .withArguments(unit, "fail", properties, std::vector<sdbus::Struct<std::string, Properties>>{})
            .storeResultsTo(job);
        while (result.empty()) {
          const auto left = std::chrono::ceil<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
          if (left <= 0ms) {
            break;
          }
          if (!bus->processPendingEvent()) {
            const auto data = bus->getEventLoopPollData();
            pollfd fd{.fd = data.fd, .events = data.events};
            if (::poll(&fd, 1, static_cast<int>(left.count())) < 0 && errno != EINTR) {
              break;
            }
          }
        }
        if (result == "done") {
          return true;
        }
        kLog.warn("could not start {}: {}", unit, result.empty() ? "no job result" : result);
      } catch (const std::exception& error) {
        kLog.warn("could not create application scope: {}", error.what());
      }
      return false;
    }

  } // namespace app_scope

  bool runAsyncAsSystemdService(
      const std::vector<std::string>& args, const std::string& appName, const std::string& activationToken,
      const std::string& workingDir, const std::vector<EnvOverride>& env
  ) {
#ifdef __linux__
    if (args.empty() || args.front().empty()) {
      return false;
    }
    if (runningUnderSystemdUserManager()) {
      return startSystemdService(args, activationToken, workingDir, appName, env);
    }
#endif
    return runAsync(args, activationToken, workingDir, env);
  }

  bool notifyServiceReady(std::string_view socketPath) {
    if (socketPath.empty()) {
      return true;
    }
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (socketPath.size() >= sizeof(address.sun_path) || (socketPath.front() != '/' && socketPath.front() != '@')) {
      errno = EINVAL;
      return false;
    }
    std::memcpy(address.sun_path, socketPath.data(), socketPath.size());
    const bool abstract = socketPath.front() == '@';
    if (abstract) {
      address.sun_path[0] = '\0';
    }
    const auto length = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + socketPath.size() + !abstract);
    const int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
      return false;
    }
    constexpr std::string_view ready = "READY=1";
    ssize_t sent;
    do {
      sent = sendto(fd, ready.data(), ready.size(), MSG_NOSIGNAL, reinterpret_cast<sockaddr*>(&address), length);
    } while (sent < 0 && errno == EINTR);
    const int sendError = errno;
    close(fd);
    errno = sendError;
    return sent == static_cast<ssize_t>(ready.size());
  }

  bool isDirectSystemdService(pid_t currentPid, const char* systemdExecPid) {
    if (currentPid <= 0 || systemdExecPid == nullptr || systemdExecPid[0] == '\0') {
      return false;
    }
    pid_t parsed = 0;
    const std::string_view value(systemdExecPid);
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    return error == std::errc{} && end == value.data() + value.size() && parsed == currentPid;
  }

} // namespace process
