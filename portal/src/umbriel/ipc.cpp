#include "umbriel/ipc.h"

#include "loop/loop.h"
#include "umbriel-ipc/client.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <nlohmann/json.hpp>
#include <print>
#include <string_view>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace xdpu {

  namespace {

    void closeFd(int fd) {
      if (fd >= 0) {
        while (::close(fd) < 0 && errno == EINTR) {
        }
      }
    }

  } // namespace

  struct UmbrielIpc::Impl {
    Loop& loop;
    ScreenCastHandler screenCastHandler;
    FocusHandler focusedWindowHandler;
    FocusHandler focusedOutputHandler;
    int fd = -1;
    int watch = 0;
    std::string input;
    std::string output;
    size_t writeOffset = 0;

    Impl(
        Loop& loop, ScreenCastHandler screenCastHandler, FocusHandler focusedWindowHandler,
        FocusHandler focusedOutputHandler
    )
        : loop(loop), screenCastHandler(std::move(screenCastHandler)),
          focusedWindowHandler(std::move(focusedWindowHandler)), focusedOutputHandler(std::move(focusedOutputHandler)) {
      fd = pollen::umbriel::ipc::connectSocket();
      if (fd < 0) {
        std::println(stderr, "umbriel-ipc: cannot connect to Umbriel");
        return;
      }

      watch = loop.addFd(fd, EPOLLIN | EPOLLERR | EPOLLHUP, [this](uint32_t events) { readable(events); });
      if (watch == 0) {
        disconnect();
        return;
      }
      // Umbriel tracks screencast-session on this subscription until we close the connection.
      output = R"({"cmd":"subscribe","events":["screencast","windows","workspaces"]})"
               "\n";
      flushOutput();
    }

    ~Impl() {
      if (watch != 0) {
        loop.removeFd(watch);
      }
      closeFd(fd);
    }

    void disconnect() {
      if (watch != 0) {
        loop.removeFd(watch);
        watch = 0;
      }
      closeFd(fd);
      fd = -1;
      output.clear();
      input.clear();
      writeOffset = 0;
    }

    void flushOutput() {
      while (fd >= 0 && writeOffset < output.size()) {
        const ssize_t size = send(fd, output.data() + writeOffset, output.size() - writeOffset, MSG_NOSIGNAL);
        if (size > 0) {
          writeOffset += static_cast<size_t>(size);
          continue;
        }
        if (size < 0 && errno == EINTR) {
          continue;
        }
        if (size < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
          loop.updateFd(watch, EPOLLIN | EPOLLOUT | EPOLLERR | EPOLLHUP);
          return;
        }
        std::println(stderr, "umbriel-ipc: send failed: {}", std::strerror(errno));
        disconnect();
        return;
      }
      output.clear();
      writeOffset = 0;
      if (watch != 0) {
        loop.updateFd(watch, EPOLLIN | EPOLLERR | EPOLLHUP);
      }
    }

    void setScreenCastActive(bool active) {
      if (fd < 0) {
        return;
      }
      output += nlohmann::json{{"cmd", "screencast-session"}, {"active", active}}.dump();
      output.push_back('\n');
      flushOutput();
    }

    void readable(uint32_t events) {
      if ((events & (EPOLLERR | EPOLLHUP)) != 0) {
        disconnect();
        return;
      }
      if ((events & EPOLLOUT) != 0) {
        flushOutput();
        if (fd < 0) {
          return;
        }
      }
      if ((events & EPOLLIN) == 0) {
        return;
      }

      char buffer[4096];
      while (true) {
        const ssize_t size = recv(fd, buffer, sizeof(buffer), 0);
        if (size > 0) {
          input.append(buffer, static_cast<size_t>(size));
          continue;
        }
        if (size == 0) {
          disconnect();
          return;
        }
        if (errno == EINTR) {
          continue;
        }
        if (errno != EAGAIN && errno != EWOULDBLOCK) {
          std::println(stderr, "umbriel-ipc: receive failed: {}", std::strerror(errno));
          disconnect();
          return;
        }
        break;
      }

      while (true) {
        const size_t newline = input.find('\n');
        if (newline == std::string::npos) {
          break;
        }
        const std::string line = input.substr(0, newline);
        input.erase(0, newline + 1);
        try {
          handleLine(line);
        } catch (const nlohmann::json::exception& error) {
          std::println(stderr, "umbriel-ipc: ignoring malformed event: {}", error.what());
        }
      }
      if (input.size() > 1024 * 1024) {
        std::println(stderr, "umbriel-ipc: event exceeds 1 MiB without newline; disconnecting");
        disconnect();
      }
    }

    void handleLine(std::string_view line) {
      const auto event = nlohmann::json::parse(line, nullptr, false);
      if (event.is_discarded() || !event.is_object()) {
        return;
      }
      const auto data = event.find("data");
      if (data == event.end()) {
        return;
      }

      const std::string eventName = event.value("event", "");
      if (eventName == "windows") {
        std::optional<std::string> focused;
        if (data->is_array()) {
          for (const auto& window : *data) {
            if (window.is_object() && window.value("active", false)) {
              const std::string identifier = window.value("id", "");
              if (!identifier.empty()) {
                focused = identifier;
              }
              break;
            }
          }
        }
        if (focusedWindowHandler) {
          focusedWindowHandler(focused);
        }
        return;
      }
      if (eventName == "workspaces") {
        std::optional<std::string> focused;
        if (data->is_array()) {
          for (const auto& workspace : *data) {
            if (workspace.is_object() && workspace.value("focused", false)) {
              const std::string output = workspace.value("output", "");
              if (!output.empty()) {
                focused = output;
              }
              break;
            }
          }
        }
        if (focusedOutputHandler) {
          focusedOutputHandler(focused);
        }
        return;
      }
      if (eventName != "screencast" || !data->is_object()) {
        return;
      }

      ScreenCastCommand command;
      if (const auto serial = data->find("serial"); serial != data->end() && serial->is_number_unsigned()) {
        command.serial = serial->get<uint64_t>();
      } else {
        return;
      }

      const std::string kind = data->value("kind", "");
      if (kind == "clear") {
        command.kind = ScreenCastCommand::Kind::Clear;
      } else if (kind == "output") {
        command.kind = ScreenCastCommand::Kind::Output;
        command.value = data->value("output", "");
      } else if (kind == "window") {
        command.kind = ScreenCastCommand::Kind::Window;
        command.value = data->value("identifier", "");
      } else if (kind == "follow_window") {
        command.kind = ScreenCastCommand::Kind::FollowWindow;
      } else if (kind == "follow_output") {
        command.kind = ScreenCastCommand::Kind::FollowOutput;
      } else if (kind == "follow_stop") {
        command.kind = ScreenCastCommand::Kind::FollowStop;
      } else {
        return;
      }
      if ((command.kind == ScreenCastCommand::Kind::Output || command.kind == ScreenCastCommand::Kind::Window)
          && command.value.empty()) {
        return;
      }
      if (screenCastHandler) {
        screenCastHandler(command);
      }
    }
  };

  UmbrielIpc::UmbrielIpc(
      Loop& loop, ScreenCastHandler screenCastHandler, FocusHandler focusedWindowHandler,
      FocusHandler focusedOutputHandler
  )
      : m_impl(
            std::make_unique<Impl>(
                loop, std::move(screenCastHandler), std::move(focusedWindowHandler), std::move(focusedOutputHandler)
            )
        ) {}

  UmbrielIpc::~UmbrielIpc() = default;

  bool UmbrielIpc::connected() const { return m_impl->fd >= 0; }

  void UmbrielIpc::setScreenCastActive(bool active) { m_impl->setScreenCastActive(active); }

} // namespace xdpu
