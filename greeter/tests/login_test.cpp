#include "login/discovery.h"
#include "login/greetd_client.h"
#include "tests/test_check.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {
  using greeter::Message;
  using greeter::Session;
  using nlohmann::json;
  namespace fs = std::filesystem;

  constexpr auto kSuccess = R"({"type":"success"})";
  constexpr auto kSecret = R"({"type":"auth_message","auth_message_type":"secret","auth_message":"Password:"})";
  constexpr auto kCancel = R"({"type":"cancel_session"})";
  const Session kSession{
      .id = "one",
      .name = "One",
      .cmd = {"wm", "two words"},
      .env = {"XDG_SESSION_TYPE=wayland", "XDG_SESSION_DESKTOP=one"}
  };

  void accounts() {
    char passwd[] = "root:x:0:0::/:/bin/sh\nservice:x:999:42::/:/bin/sh\n"
                    "greeter:x:1000:1000::/:/bin/sh\nlocal-greeter:x:1001:1001::/:/bin/sh\n"
                    "blocked:x:1002:1002::/:/usr/sbin/nologin\nother:x:1003:1003::/:/bin/false\n"
                    "dynamic:x:62000:62000::/:/bin/sh\n";
    auto* file = ::fmemopen(passwd, sizeof(passwd) - 1, "r");
    TEST_CHECK(file);
    TEST_CHECK(greeter::discovery::accounts(file, 1001).empty());
    std::fclose(file);
    char interactive[] =
        "z:x:1200:1200::/missing:/bin/sh\na:x:1000:1000::/missing:/bin/bash\nz:x:1200:1200::/missing:/bin/sh\n";
    file = ::fmemopen(interactive, sizeof(interactive) - 1, "r");
    TEST_CHECK(file);
    TEST_CHECK(greeter::discovery::accounts(file, 1001) == std::vector<std::string>{"a", "z"});
    std::fclose(file);
  }

  void sessions(const fs::path& root) {
    const fs::path dirs[]{root / "local", root / "system"};
    for (const auto& dir : dirs) {
      TEST_CHECK(fs::create_directory(dir));
      fs::permissions(dir, fs::perms::owner_all);
    }
    const auto add = [](const fs::path& file, std::string_view body) {
      std::ofstream stream(file);
      stream << "[Desktop Entry]\nType=Application\nName=Window Manager\n" << body << '\n';
      TEST_CHECK(stream.good());
      stream.close();
      fs::permissions(file, fs::perms::owner_read | fs::perms::owner_write);
    };
    constexpr auto usable = "Exec=/proc/self/exe";
    add(dirs[1] / "hidden.desktop", usable);
    add(dirs[0] / "hidden.desktop", "Hidden=true");
    add(dirs[1] / "nodisplay.desktop", "Exec=/proc/self/exe\nNoDisplay=true");
    add(dirs[1] / "other.txt", usable);
    add(dirs[1] / "missing.desktop", "Exec=/missing/program");
    add(dirs[1] / "try.desktop", "Exec=/proc/self/exe\nTryExec=/missing/program");
    add(dirs[1] / "badquote.desktop", "Exec=/proc/self/exe \"no end");
    add(dirs[1] / "pipe.desktop", "Exec=/proc/self/exe | other");
    add(dirs[1] / "code.desktop", "Exec=/proc/self/exe %Q");
    add(dirs[1] / "embedded.desktop", "Exec=/proc/self/exe --list=%F");
    add(dirs[1] / "empty.desktop", "Exec=%U");
    add(dirs[1] / "writable.desktop", usable);
    fs::permissions(dirs[1] / "writable.desktop", fs::perms::others_write, fs::perm_options::add);
    TEST_CHECK(greeter::discovery::scan(dirs, ::getuid()).empty());
    add(dirs[1] / "chosen.desktop", usable);
    const auto chosen = dirs[0] / "chosen.desktop";
    add(chosen,
        "Exec=/proc/self/exe \"two words\" \"\" 100%% %c %i %k "
        "%U\nTryExec=/proc/self/exe\nIcon=wm\nDesktopNames=WM;Other;");
    auto found = greeter::discovery::scan(dirs, ::getuid());
    TEST_CHECK(found.size() == 1);
    TEST_CHECK(found[0].id == "chosen" && found[0].name == "Window Manager");
    TEST_CHECK(
        found[0].cmd
        == std::vector<std::string>{
            "/proc/self/exe", "two words", "", "100%", "Window Manager", "--icon", "wm", chosen.string()
        }
    );
    TEST_CHECK(
        found[0].env
        == std::vector<std::string>{
            "XDG_SESSION_TYPE=wayland", "XDG_SESSION_DESKTOP=chosen", "XDG_CURRENT_DESKTOP=WM:Other"
        }
    );
    add(dirs[1] / "same-name.desktop", usable);
    found = greeter::discovery::scan(dirs, ::getuid());
    TEST_CHECK(found.size() == 2 && found[1].id == "same-name");
    TEST_CHECK(found[1].env == std::vector<std::string>{"XDG_SESSION_TYPE=wayland", "XDG_SESSION_DESKTOP=same-name"});
  }

  struct Peer {
    std::vector<std::pair<Message, std::string>> events;
    greeter::GreetdClient client{[this](Message kind, std::string_view text) { events.emplace_back(kind, text); }};
    int fd = -1;

    explicit Peer(int listener) {
      TEST_CHECK(client.start("manual@example", kSession));
      fd = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
      TEST_CHECK(fd >= 0);
      TEST_CHECK(request() == json{{"type", "create_session"}, {"username", "manual@example"}});
      TEST_CHECK(client.pollTimeoutMs() > 0 && client.pollTimeoutMs() <= 60000);
    }
    ~Peer() {
      if (fd >= 0) {
        ::close(fd);
      }
    }

    pollfd interests() {
      std::vector<pollfd> fds;
      client.addPollFds(fds);
      TEST_CHECK(fds.size() == 1);
      return fds.front();
    }

    void step() {
      std::vector<pollfd> fds{{-1, 0, 0}};
      const auto start = client.addPollFds(fds);
      TEST_CHECK(::poll(fds.data(), fds.size(), 1000) == 1);
      client.dispatch(fds, start);
    }

    json request() {
      std::string frame;
      std::array<char, 65536> bytes;
      do {
        TEST_CHECK(interests().events & POLLOUT);
        step();
        for (;;) {
          const auto n = ::recv(fd, bytes.data(), bytes.size(), 0);
          if (n <= 0) {
            break;
          }
          frame.append(bytes.data(), static_cast<std::size_t>(n));
        }
      } while (interests().events & POLLOUT);
      std::uint32_t length;
      TEST_CHECK(frame.size() >= sizeof(length));
      std::memcpy(&length, frame.data(), sizeof(length));
      TEST_CHECK(frame.size() == sizeof(length) + length);
      return json::parse(std::string_view(frame).substr(sizeof(length)), nullptr, false);
    }

    void send(std::string_view bytes) {
      TEST_CHECK(::send(fd, bytes.data(), bytes.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(bytes.size()));
      step();
    }
    void header(std::uint32_t length) {
      const std::string_view bytes(reinterpret_cast<const char*>(&length), sizeof(length));
      send(bytes.substr(0, 1));
      send(bytes.substr(1));
    }
    void reply(std::string_view payload) {
      header(static_cast<std::uint32_t>(payload.size()));
      send(payload.substr(0, 1));
      if (payload.size() > 1) {
        send(payload.substr(1));
      }
    }
    void expect(Message kind, std::string_view text = {}) {
      TEST_CHECK(events.size() == 1 && events[0].first == kind && events[0].second == text);
      events.clear();
    }
  };

  void conversation(int listener) {
    Peer peer(listener);
    TEST_CHECK(!peer.client.answer("early"));
    peer.reply(R"({"type":"auth_message","auth_message_type":"info","auth_message":"Welcome"})");
    peer.expect(Message::Info, "Welcome");
    TEST_CHECK(peer.request() == json{{"type", "post_auth_message_response"}});
    peer.reply(R"({"type":"auth_message","auth_message_type":"error","auth_message":"Notice"})");
    peer.expect(Message::Error, "Notice");
    TEST_CHECK(peer.request() == json{{"type", "post_auth_message_response"}});
    peer.reply(R"({"type":"auth_message","auth_message_type":"visible","auth_message":"OTP:"})");
    peer.expect(Message::Visible, "OTP:");
    TEST_CHECK(peer.client.answer({}));
    TEST_CHECK(peer.request() == json{{"type", "post_auth_message_response"}, {"response", ""}});
    peer.reply(kSecret);
    peer.expect(Message::Secret, "Password:");
    TEST_CHECK(peer.client.pollTimeoutMs() == -1 && !(peer.interests().events & POLLOUT));
    const int small = 4096;
    TEST_CHECK(::setsockopt(peer.interests().fd, SOL_SOCKET, SO_SNDBUF, &small, sizeof(small)) == 0);
    const auto answer = std::string(65536, 'a') + "\"\\\n\tést";
    TEST_CHECK(peer.client.answer(answer));
    TEST_CHECK(!peer.client.answer("duplicate"));
    TEST_CHECK(peer.request() == json{{"type", "post_auth_message_response"}, {"response", answer}});
    peer.reply(kSuccess);
    TEST_CHECK(peer.events.empty());
    TEST_CHECK(peer.request() == json{{"type", "start_session"}, {"cmd", kSession.cmd}, {"env", kSession.env}});
    TEST_CHECK(peer.client.starting() && peer.events.empty());
    peer.client.cancel();
    TEST_CHECK(!peer.client.start("second", kSession));
    peer.reply(kSuccess);
    peer.expect(Message::Success);
    TEST_CHECK(peer.client.pollTimeoutMs() == -1);
  }

  void cancellation(int listener) {
    Peer peer(listener);
    peer.client.cancel();
    const Session other{.id = "other", .cmd = {"other"}, .env = {"XDG_SESSION_DESKTOP=other"}};
    TEST_CHECK(peer.client.start("another", other));
    TEST_CHECK(!(peer.interests().events & POLLOUT));
    peer.reply(kSuccess);
    TEST_CHECK(peer.events.empty() && peer.request() == json::parse(kCancel));
    peer.reply(kSuccess);
    TEST_CHECK(peer.request() == json{{"type", "create_session"}, {"username", "another"}});
    peer.reply(kSecret);
    peer.expect(Message::Secret, "Password:");
    TEST_CHECK(peer.client.answer("unsent"));
    peer.client.cancel();
    TEST_CHECK(peer.request() == json::parse(kCancel));
    TEST_CHECK(peer.client.start("another", other));
    peer.reply(kSuccess);
    TEST_CHECK(peer.request() == json{{"type", "create_session"}, {"username", "another"}});
    peer.reply(kSuccess);
    TEST_CHECK(peer.request() == json{{"type", "start_session"}, {"cmd", other.cmd}, {"env", other.env}});
    peer.reply(R"({"type":"error","error_type":"error","description":"cannot start"})");
    peer.expect(Message::Failed);
    TEST_CHECK(peer.request() == json::parse(kCancel));
    peer.reply(kSuccess);
    TEST_CHECK(peer.events.empty() && peer.client.pollTimeoutMs() == -1);
  }

  void retry(int listener) {
    Peer peer(listener);
    peer.reply(kSecret);
    peer.expect(Message::Secret, "Password:");
    // A peer can also echo an answer in a failure description. Neither direction may be logged.
    int capture[2];
    TEST_CHECK(::pipe2(capture, O_CLOEXEC | O_NONBLOCK) == 0);
    const int out = ::dup(STDOUT_FILENO);
    const int err = ::dup(STDERR_FILENO);
    TEST_CHECK(out >= 0 && err >= 0);
    TEST_CHECK(::dup2(capture[1], STDOUT_FILENO) >= 0 && ::dup2(capture[1], STDERR_FILENO) >= 0);
    const bool sent = peer.client.answer("sensitive-marker") && peer.request().at("response") == "sensitive-marker";
    peer.reply(R"({"type":"error","error_type":"auth_error","description":"sensitive-marker"})");
    std::fflush(nullptr);
    TEST_CHECK(::dup2(out, STDOUT_FILENO) >= 0 && ::dup2(err, STDERR_FILENO) >= 0);
    ::close(out);
    ::close(err);
    ::close(capture[1]);
    std::string log;
    char bytes[1024];
    for (;;) {
      const auto n = ::read(capture[0], bytes, sizeof(bytes));
      TEST_CHECK(n >= 0);
      if (!n) {
        break;
      }
      log.append(bytes, static_cast<std::size_t>(n));
    }
    ::close(capture[0]);
    TEST_CHECK(sent && !log.contains("sensitive-marker"));
    peer.expect(Message::Failed);
    TEST_CHECK(peer.client.start("retry", kSession));
    TEST_CHECK(peer.request() == json::parse(kCancel));
    peer.reply(kSuccess);
    TEST_CHECK(peer.request().at("username") == "retry");
    peer.reply(kSuccess);
    TEST_CHECK(peer.request().at("type") == "start_session");
    ::close(std::exchange(peer.fd, -1));
    peer.step();
    peer.expect(Message::Failed);
    TEST_CHECK(peer.client.start("retry", kSession));
    peer.fd = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    TEST_CHECK(peer.fd >= 0 && peer.request().at("type") == "create_session");
    peer.reply(kSecret);
    peer.expect(Message::Secret, "Password:");
    peer.client.cancel();
    TEST_CHECK(peer.request() == json::parse(kCancel));
    peer.reply(kSuccess);
    TEST_CHECK(peer.events.empty());
  }

  void invalidFrames(int listener) {
    for (const auto* data :
         {"{", "null", "{\"type\":\"\xff\"}", R"({"type":"error","type":"success"})",
          R"({"type":"success","extra":true})",
          R"({"type":"auth_message","auth_message_type":"unknown","auth_message":"Password:"})"}) {
      Peer peer(listener);
      peer.reply(data);
      peer.expect(Message::Failed);
    }
    for (const auto size : {0U, 1024U * 1024U + 1}) {
      Peer peer(listener);
      peer.header(size);
      peer.expect(Message::Failed);
    }
    {
      Peer peer(listener);
      peer.reply(kSecret);
      peer.expect(Message::Secret, "Password:");
      TEST_CHECK(!peer.client.answer(std::string_view("abc\0def", 7)));
      TEST_CHECK(peer.request() == json::parse(kCancel));
    }
    {
      Peer peer(listener);
      peer.reply(kSuccess);
      peer.send("x");
      peer.expect(Message::Failed);
    }
    {
      Peer peer(listener);
      peer.reply(kSuccess);
      TEST_CHECK(peer.request().at("type") == "start_session");
      peer.reply(kSecret);
      peer.expect(Message::Failed);
    }
  }
} // namespace

int main() {
  char root[] = "/tmp/pollen-login-XXXXXX";
  TEST_CHECK(::mkdtemp(root));
  accounts();
  sessions(root);
  const auto path = fs::path(root) / "greetd";
  TEST_CHECK(::setenv("GREETD_SOCK", path.c_str(), 1) == 0);
  greeter::GreetdClient unavailable([](Message, std::string_view) { TEST_CHECK(false); });
  TEST_CHECK(!unavailable.start("user", kSession));
  const int listener = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  TEST_CHECK(listener >= 0);
  sockaddr_un addr{.sun_family = AF_UNIX};
  TEST_CHECK(path.native().size() < sizeof(addr.sun_path));
  std::memcpy(addr.sun_path, path.c_str(), path.native().size() + 1);
  TEST_CHECK(::bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 && ::listen(listener, 1) == 0);
  TEST_CHECK(!unavailable.start("user", {}) && !unavailable.start("", kSession));
  conversation(listener);
  cancellation(listener);
  retry(listener);
  invalidFrames(listener);
  ::close(listener);
  fs::remove_all(root);
}
