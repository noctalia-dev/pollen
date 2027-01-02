#include "manager/worker.h"

#include "auth/attempt.h"
#include "auth/pam_protocol.h"
#include "ipc/lock.h"
#include "login/discovery.h"
#include "login/files.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <grp.h>
#include <poll.h>
#include <print>
#include <string_view>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>

extern "C" {
#include <sys/pidfd.h>
}

namespace greeter::manager {
  namespace {
    [[noreturn]] void launchError(const char* operation, const char* subject = nullptr, int status = 126) {
      const char* reason = std::strerror(errno);
      if (subject) {
        // GCC 14 has no std::format debug presentation ({:?}).
        g_autofree char* escaped = g_strescape(subject, nullptr);
        // std::println would throw on a closed stderr and lose the exit status.
        // NOLINTNEXTLINE(modernize-use-std-print)
        std::fprintf(stderr, "pollen-login: cannot %s \"%s\": %s\n", operation, escaped, reason);
      } else {
        // NOLINTNEXTLINE(modernize-use-std-print)
        std::fprintf(stderr, "pollen-login: cannot %s: %s\n", operation, reason);
      }
      ::_exit(status);
    }

    void setVariable(const char* key, const char* value) {
      if (::setenv(key, value, 1) != 0) {
        launchError("set session variable", key);
      }
    }

    void prepare(const Identity& user, char** environment, const char* socket) {
      if (!environment) {
        std::fputs("pollen-login: PAM did not return a session environment\n", stderr);
        ::_exit(126);
      }
      if (::clearenv() != 0) {
        std::fputs("pollen-login: cannot clear the inherited environment\n", stderr);
        ::_exit(126);
      }
      setVariable("PATH", "/usr/local/bin:/usr/bin:/bin");
      for (auto** item = environment; *item; ++item) {
        if (::putenv(*item) != 0) {
          // PAM entries can contain secrets. Never include the entry in the diagnostic.
          launchError("import the PAM session environment");
        }
      }
      // A PAM-generated PATH can omit the installation prefix needed by pollen-session.
      const std::string path = ::getenv("PATH");
      if (!(":" + path + ":").contains(":" POLLEN_LOGIN_BINDIR ":")) {
        setVariable("PATH", (path + ":" POLLEN_LOGIN_BINDIR).c_str());
      }
      for (const auto* key :
           {pam::kLoginSocket, pam::kKeyring, "WAYLAND_SOCKET", "WAYLAND_DISPLAY", "DISPLAY", "XAUTHORITY",
            "UMBRIEL_SOCKET", pollen::lock::loginLayout, pollen::lock::loginOutput, "NOTIFY_SOCKET"}) {
        if (::unsetenv(key) != 0) {
          launchError("unset session variable", key);
        }
      }
      if (socket) {
        setVariable(pam::kLoginSocket, socket);
        setVariable(pollen::lock::loginLayout, "/var/lib/pollen-login-appearance/outputs.toml");
        const auto output = files::readLockOutput(sharedDirectory, 0);
        if (!output.empty()) {
          setVariable(pollen::lock::loginOutput, output.c_str());
        }
      }
      setVariable("USER", user.name.c_str());
      setVariable("LOGNAME", user.name.c_str());
      setVariable("HOME", user.home.c_str());
      setVariable("SHELL", user.shell.c_str());
    }

    [[noreturn]] void launch(
        pid_t parent, const Identity& user, const Session& session, char** environment, const char* socket,
        const Target& target
    ) {
      ::signal(SIGTERM, SIG_DFL);
      ::signal(SIGINT, SIG_DFL);
      if (!Terminal::claim(target.vt)) {
        ::_exit(126);
      }
      if (::close_range(3, ~0U, 0) < 0) {
        launchError("close inherited file descriptors");
      }
      if (::setresgid(user.gid, user.gid, user.gid) != 0) {
        launchError("set the session group ID");
      }
      if (::setresuid(user.uid, user.uid, user.uid) != 0) {
        launchError("set the session user ID");
      }
      // Pollen's session launcher must run its exit trap to stop user services.
      if (::prctl(PR_SET_PDEATHSIG, session.id == "pollen" ? SIGTERM : SIGKILL) != 0) {
        launchError("set the parent death signal");
      }
      if (::getppid() != parent) {
        std::fputs("pollen-login: PAM worker exited during session launch\n", stderr);
        ::_exit(126);
      }
      if (::chdir(user.home.c_str()) != 0) {
        launchError("enter home directory", user.home.c_str());
      }
      prepare(user, environment, socket);
      setVariable("UMBRIEL_HANDOFF_SOCKET", target.handoff.c_str());
      std::vector<char*> args;
      args.reserve(session.cmd.size() + 1);
      for (const auto& arg : session.cmd) {
        args.push_back(const_cast<char*>(arg.c_str()));
      }
      args.push_back(nullptr);
      ::execv(args[0], args.data());
      launchError("execute", args[0], 127);
    }

    bool waitForExit(int pidFd) {
      // Leave room for VT and PAM cleanup within the manager's two seconds.
      // SIGTERM may arrive just after the socket hangup.
      using namespace std::chrono;
      const auto deadline = steady_clock::now() + milliseconds(1200);
      pollfd exited{pidFd, POLLIN, 0};
      while (pidFd >= 0) {
        const auto remaining = ceil<milliseconds>(deadline - steady_clock::now()).count();
        if (remaining <= 0) {
          break;
        }
        const auto result = ::poll(&exited, 1, static_cast<int>(remaining));
        if (result >= 0 || errno != EINTR) {
          return result == 1 && (exited.revents & POLLIN);
        }
      }
      return false;
    }

    void stopSession(pid_t child, int pidFd, int vt) {
      // The control socket can close before the kernel reparents the worker.
      // Handle both orderly shutdown and manager loss here, while we still
      // know which VT belonged to this session.
      g_autofd int watch = vt != kVT ? ::open(pam::kActiveTerminal, O_RDONLY | O_CLOEXEC) : -1;
      char active[32];
      const bool watching = watch >= 0 && ::pread(watch, active, sizeof(active), 0) > 0;
      // The session becomes its own process group in launch(). Shutdown can
      // race setsid(), in which case only the child exists.
      if (::kill(-child, SIGTERM) != 0 && errno == ESRCH) {
        ::kill(child, SIGTERM);
      }
      if (!waitForExit(pidFd)) {
        ::kill(-child, SIGKILL);
        ::kill(child, SIGKILL);
      }
      if (watching) {
        Terminal::release(vt, watch);
      }
    }

    bool
    run(PamSession& pam, const Identity& user, const Session& session, int control, const Target& target,
        const char* socket = nullptr) {
      const pid_t supervisor = ::getppid();
      const auto current = identity(user.name);
      if (stopping
          || !current
          || current->uid != user.uid
          || current->gid != user.gid
          || ::setgid(user.gid) != 0
          || ::initgroups(user.name.c_str(), user.gid) != 0
          || ::prctl(PR_SET_PDEATHSIG, SIGKILL) != 0
          || ::getppid() != supervisor
          || ::chown(target.handoff.c_str(), user.uid, static_cast<gid_t>(-1)) != 0
          || !pam.open(session, target.vt)
          // Credential changes above reset this, and PAM still holds the password.
          || ::prctl(PR_SET_DUMPABLE, 0) != 0
          || stopping) {
        std::fputs("pollen-login: session setup failed\n", stderr);
        return false;
      }
      Control go{};
      const Prepared prepared{user.uid, socket != nullptr || session.id == "pollen"};
      if (::send(control, &prepared, sizeof(prepared), MSG_NOSIGNAL) != sizeof(prepared)
          || ::recv(control, &go, sizeof(go), 0) != sizeof(go)
          || go != Control::Launch
          // Once launched, keep the worker alive long enough to end PAM
          // and return the console even if the manager dies.
          || (!socket && ::prctl(PR_SET_PDEATHSIG, SIGTERM) != 0)
          || ::getppid() != supervisor
          || stopping) {
        return false;
      }
      const pid_t parent = ::getpid();
      const pid_t child = ::fork();
      if (child == 0) {
        launch(parent, user, session, pam.environment(), socket, target);
      }
      if (child < 0) {
        return false;
      }
      g_autofd int pidFd = ::pidfd_open(child, 0);
      pollfd events[]{{pidFd, POLLIN, 0}, {control, 0, 0}};
      // The control socket also wakes poll if the supervisor exited just
      // before we started waiting for the child.
      if (pidFd < 0 || ::send(control, &child, sizeof(child), MSG_NOSIGNAL) != sizeof(child)) {
        stopping = 1;
      }
      while (!stopping && ::poll(events, 2, -1) < 0 && errno == EINTR) {
      }
      if (!(events[0].revents & POLLIN)) {
        stopSession(child, pidFd, target.vt);
      }
      ::close(control);
      int status = 0;
      for (;;) {
        if (::waitpid(child, &status, 0) == child) {
          if (WIFSIGNALED(status)) {
            std::println(stderr, "pollen-login: session terminated by signal {}", WTERMSIG(status));
          } else if (WIFEXITED(status) && WEXITSTATUS(status) != 0) {
            std::println(stderr, "pollen-login: session exited with status {}", WEXITSTATUS(status));
          }
          return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        }
        if (errno != EINTR) {
          return false;
        }
      }
    }
  } // namespace

  bool runGreeter(int control, const Identity& user, const std::string& path, const Target& target) {
    const Session greeter{
        .cmd = {POLLEN_LOGIN_UMBRIEL, "--greeter", POLLEN_LOGIN_UI}, .env = {"XDG_SESSION_TYPE=wayland"}
    };
    PamSession pam(PamSession::Greeter{});
    return pam.authorize(user, target.tty()) && run(pam, user, greeter, control, target, path.c_str());
  }

  bool runLogin(
      int control, const LoginPolicy& policy, int client, std::string_view account, Method method, const Target& target
  ) {
    using namespace greeter::pam;
    const bool scan = method != Method::Interactive;
    // A module such as Howdy can run the camera in a child process. Keep it
    // in the scan's own process group so cancellation releases the device.
    if (scan && (::setpgid(0, 0) != 0 || stopping)) {
      return false;
    }
    const auto user = identity(account);
    PamSession transaction(method, client, control, policy.keyring);
    const auto authenticated = Control::Authenticated;
    Control selection{};
    if (!user) {
      // Unknown names get the same prompts and failure delay as real ones, so the
      // login screen cannot be used to discover accounts. The result is ignored.
      if (unknownAccount(account)) {
        static_cast<void>(transaction.authorize({.name = std::string(account)}, target.tty()));
      }
      return false;
    }
    if (user->uid == policy.greeter.uid
        || !transaction.authorize(*user, target.tty())
        || ::send(control, &authenticated, sizeof(authenticated), MSG_NOSIGNAL) != sizeof(authenticated)
        || ::recv(control, &selection, sizeof(selection), MSG_TRUNC) != sizeof(selection)
        || selection != Control::Select
        || stopping
        || activeTerminal() != kVT
        || (!scan && !awaitingPeer(client))
        || !sendFrame(client, scan ? Kind::ScanReady : Kind::Ready, {})) {
      return false;
    }
    Frame choice;
    if (choice.receive(client) != Read::Packet) {
      return false;
    }
    // A wake request and password sent just as a scan won belong to the retired worker.
    // Only the subsequent explicit session selection can commit login.
    if (scan && choice.kind() == Kind::StartFace && choice.text().empty() && choice.receive(client) != Read::Packet) {
      return false;
    }
    if (scan && choice.kind() == Kind::Answer && choice.receive(client) != Read::Packet) {
      return false;
    }
    if (choice.kind() != Kind::Session || choice.text().empty()) {
      return false;
    }
    // Only the ID crosses the trust boundary. Never accept argv or environment from the greeter.
    auto installed = sessions();
    const auto selected = std::ranges::find(installed, choice.text(), &Session::id);
    if (selected == installed.end()) {
      return false;
    }
    const auto executable = discovery::executable(selected->cmd.front());
    if (!executable) {
      return false;
    }
    selected->cmd.front() = executable->string();
    const auto authorized = Control::Authorized;
    if (activeTerminal() != kVT
        || !awaitingPeer(client)
        || ::send(control, &authorized, sizeof(authorized), MSG_NOSIGNAL) != sizeof(authorized)
        || !sendFrame(client, Kind::Result, kSuccess)) {
      return false;
    }
    ::close(client);
    Control go{};
    // Only the supervisor can advance a verified attempt into PAM session setup.
    if (::recv(control, &go, sizeof(go), 0) != sizeof(go) || go != Control::Prepare) {
      return false;
    }
    return run(transaction, *user, *selected, control, target);
  }
} // namespace greeter::manager
