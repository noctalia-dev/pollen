#include "manager/worker.h"

#include "auth/attempt.h"
#include "auth/pam_protocol.h"
#include "login/discovery.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <grp.h>
#include <poll.h>
#include <print>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>

extern "C" {
#include <sys/pidfd.h>
}

namespace greeter::manager {
  namespace {
    bool prepare(const Identity& user, char** environment, const char* socket) {
      if (!environment || ::clearenv() != 0 || ::setenv("PATH", "/usr/local/bin:/usr/bin:/bin", 1) != 0) {
        return false;
      }
      for (auto** item = environment; *item; ++item) {
        if (::putenv(*item) != 0) {
          return false;
        }
      }
      // A PAM-generated PATH can omit the installation prefix needed by pollen-session.
      std::string path = ::getenv("PATH");
      if (!(":" + path + ":").contains(":" POLLEN_LOGIN_BINDIR ":")
          && ::setenv("PATH", (path + ":" POLLEN_LOGIN_BINDIR).c_str(), 1) != 0) {
        return false;
      }
      for (const auto* key :
           {"GREETD_SOCK", pam::kLoginSocket, "WAYLAND_SOCKET", "WAYLAND_DISPLAY", "DISPLAY", "XAUTHORITY",
            "UMBRIEL_SOCKET", "UMBRIEL_GREETER_RECOVERY", "NOTIFY_SOCKET"}) {
        if (::unsetenv(key) != 0) {
          return false;
        }
      }
      // Umbriel --greeter currently checks GREETD_SOCK before launching the UI.
      if (socket
          && (::setenv(pam::kLoginSocket, socket, 1)
              || ::setenv("GREETD_SOCK", socket, 1)
              || ::setenv("UMBRIEL_GREETER_RECOVERY", "1", 1)
              || ::setenv("UMBRIEL_GREETER_OUTPUTS", "/var/lib/pollen-login-appearance/outputs.toml", 1))) {
        return false;
      }
      return ::setenv("USER", user.name.c_str(), 1) == 0
          && ::setenv("LOGNAME", user.name.c_str(), 1) == 0
          && ::setenv("HOME", user.home.c_str(), 1) == 0
          && ::setenv("SHELL", user.shell.c_str(), 1) == 0;
    }

    [[noreturn]] void launch(
        pid_t parent, const Identity& user, const Session& session, char** environment, const char* socket,
        const Target& target
    ) {
      ::signal(SIGTERM, SIG_DFL);
      ::signal(SIGINT, SIG_DFL);
      const int terminal = ::open(("/dev/" + target.tty()).c_str(), O_NOCTTY | O_RDWR | O_CLOEXEC);
      if (terminal < 0
          || ::setsid() < 0
          || activeTerminal() != target.vt
          || ::ioctl(terminal, TIOCSCTTY, 0) < 0
          || ::dup2(terminal, STDIN_FILENO) < 0
          || ::close_range(3, ~0U, 0) < 0
          || ::setresgid(user.gid, user.gid, user.gid) != 0
          || ::setresuid(user.uid, user.uid, user.uid) != 0
          // Pollen's session launcher must run its exit trap to stop user services.
          || ::prctl(PR_SET_PDEATHSIG, session.id == "pollen" ? SIGTERM : SIGKILL) != 0
          || ::getppid() != parent
          || ::chdir(user.home.c_str()) != 0
          || !prepare(user, environment, socket)
          || ::setenv("UMBRIEL_HANDOFF_SOCKET", target.handoff.c_str(), 1) != 0) {
        ::_exit(126);
      }
      std::vector<char*> args;
      args.reserve(session.cmd.size() + 1);
      for (const auto& arg : session.cmd) {
        args.push_back(const_cast<char*>(arg.c_str()));
      }
      args.push_back(nullptr);
      ::execv(args[0], args.data());
      ::_exit(127);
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
    PamSession pam(PamSession::Role::Greeter, -1);
    return pam.authorize(user, target.tty()) && run(pam, user, greeter, control, target, path.c_str());
  }

  bool runLogin(int control, uid_t greeter, int client, std::string_view account, Method method, const Target& target) {
    using namespace greeter::pam;
    const bool scan = method == Method::Fingerprint;
    const auto user = identity(account);
    PamSession transaction(scan ? PamSession::Role::Fingerprint : PamSession::Role::User, client);
    const auto authenticated = Control::Authenticated;
    Control selection{};
    if (!user
        || user->uid == greeter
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
    // A password sent just as a scan won belongs to the retired worker. Discard it without
    // forwarding it to PAM. Only the subsequent explicit session selection can commit login.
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
