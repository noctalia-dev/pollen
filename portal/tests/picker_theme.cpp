#include "picker/theme.h"
#include "render/core/color.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <print>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace {
  using nlohmann::json;

  void require(bool condition, const char* message) {
    if (!condition) {
      std::println(stderr, "{}", message);
      std::exit(EXIT_FAILURE);
    }
  }

  void testSubscription(const json& data) {
    char dir[] = "/tmp/portal-picker-XXXXXX";
    require(mkdtemp(dir) != nullptr, "could not create socket directory");
    const std::string path = std::string(dir) + "/ipc";
    require(setenv("UMBRIEL_SOCKET", path.c_str(), 1) == 0, "could not set private socket path");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, path.data(), path.size());
    const int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    require(
        listener >= 0 && bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0,
        "could not bind theme socket"
    );
    require(listen(listener, 1) == 0, "could not listen on theme socket");
    xdpu::picker::ThemeSubscription theme;
    const int peer = accept(listener, nullptr, nullptr);
    close(listener);
    unlink(path.c_str());
    rmdir(dir);
    require(peer >= 0, "picker did not connect to the theme socket");
    const auto publish = [peer](std::string_view line) {
      require(
          send(peer, line.data(), line.size(), MSG_NOSIGNAL) == static_cast<ssize_t>(line.size()),
          "could not send theme event"
      );
    };
    const auto dispatch = [&theme] {
      std::vector<pollfd> fds;
      auto& source = theme.pollSource();
      const auto start = source.addPollFds(fds);
      require(poll(fds.data(), fds.size(), 1000) == 1, "picker did not receive the theme event");
      source.dispatch(fds, start);
    };
    json event = {{"event", "theme"}, {"data", data}};
    publish(event.dump() + '\n');
    const auto initial = theme.waitForInitial(std::chrono::milliseconds(250));
    require(initial && initial->cornerRadius == 10, "initial theme was not applied");

    std::vector<int> changes;
    theme.setHandler([&changes](const auto& next) { changes.push_back(next.cornerRadius); });
    publish(event.dump() + '\n');
    event["data"]["corner_radius"] = 12;
    publish(json{{"event", "windows"}, {"data", event["data"]}}.dump() + '\n');
    dispatch();
    require(changes.empty(), "a duplicate or non-theme event changed the theme");
    publish(event.dump() + '\n');
    dispatch();
    require(changes == std::vector{12}, "live theme change was not applied");

    // A broken frame invalidates the stream. Never apply the valid-looking data after it.
    event["data"]["corner_radius"] = 14;
    publish("{\"event\":\"theme\"\n" + event.dump() + '\n');
    dispatch();
    require(changes == std::vector{12}, "a malformed stream changed the theme");
    close(peer);
  }
} // namespace

int main() {
  using namespace xdpu::picker;

  // The decoded theme payload includes nested tables the picker ignores.
  json data = {
      {"background", "#15162EFF"},
      {"text_primary", "#ECE9F4FF"},
      {"text_muted", "#A5A7C6FF"},
      {"accent_primary", "#E53935FF"},
      {"accent_secondary", "#B3B8EDFF"},
      {"warning", "#A0DDC0FF"},
      {"error", "#ED8296FF"},
      {"insert_hint", "#FFFFFF80"},
      {"border", {{"focused", "#FFFFFFFF"}}},
      {"overview", {{"background_tint", "#000000FF"}}},
      {"corner_radius", 10},
  };
  const auto theme = parseThemeEvent(data);
  require(theme.has_value(), "a complete theme event did not parse");
  require(theme->cornerRadius == 10, "corner_radius was not read");
  const Palette palette = paletteFromTheme(*theme);
  require(palette.primary == hex("#E53935FF"), "accent_primary did not become the primary role");
  require(palette.surface == hex("#15162EFF"), "background did not become the surface role");
  require(palette.onSurface == hex("#ECE9F4FF"), "text_primary did not become the on-surface role");
  require(palette.onSurfaceVariant == hex("#A5A7C6FF"), "text_muted did not become the on-surface-variant role");
  require(palette.secondary == hex("#B3B8EDFF"), "accent_secondary did not become the secondary role");
  testSubscription(data);

  data["accent_primary"] = "red";
  require(!parseThemeEvent(data), "a named color was accepted");
  data["accent_primary"] = "#12345";
  require(!parseThemeEvent(data), "a hex color with five digits was accepted");
  data["accent_primary"] = "#E53935FF";
  data["corner_radius"] = -1;
  require(!parseThemeEvent(data), "a negative corner radius was accepted");
  data["corner_radius"] = 501;
  require(!parseThemeEvent(data), "an oversized corner radius was accepted");
  data["corner_radius"] = 10.5;
  require(!parseThemeEvent(data), "a fractional corner radius was accepted");
  data["corner_radius"] = 4;
  data.erase("error");
  require(!parseThemeEvent(data), "a theme without the error color was accepted");
  require(!parseThemeEvent(json::array()), "a theme without a data object was accepted");

  require(radiusScale(12) == 1.0F, "Umbriel's 12 px radius should match the library's extra-large radius");
  require(radiusScale(0) == 0.0F, "a zero radius should square every corner");
  return EXIT_SUCCESS;
}
