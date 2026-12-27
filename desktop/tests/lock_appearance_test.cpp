#include "calendar_accounts_test.h"
#include "config/config_service.h"
#include "ipc/ipc_service.h"
#include "ipc/server.h"
#include "net/http_client.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/commands.h"
#include "pollen-desktop-ipc/lock_appearance.h"
#include "pollen-desktop-ipc/palette.h"
#include "shell/wallpaper/wallpaper_ipc.h"
#include "test_check.h"
#include "theme/theme_service.h"
#include "wayland/wayland_outputs.h"

#include <cerrno>
#include <poll.h>
#include <thread>

namespace {
  namespace ipc = pollen::desktop::ipc;
  using ipc_test::soon;
  using nlohmann::json;

  void checkPalette(ConfigService& config) {
    IpcService commands;
    HttpClient http;
    http.setOfflineMode(true);
    pollen::desktop::theme::ThemeService theme(config, http);
    theme.registerIpc(commands);
    auto reply = commands.dispatch({{"cmd", ipc::cmd::themePalette}});
    TEST_CHECK(reply && ipc::parsePalette(*reply));
    auto& colors = reply->at(ipc::kPaletteColors);
    colors["primary"] = "#01234567";
    colors["on_surface"] = "#fedcba98";
    (*reply)[ipc::kPaletteLight] = true;
    const auto parsed = ipc::parsePalette(*reply);
    TEST_CHECK(parsed && parsed->primary == rgbaHex(0x01234567) && parsed->onSurface == rgbaHex(0xfedcba98));
    (*reply)[ipc::kPaletteLight] = "false";
    TEST_CHECK(!ipc::parsePalette(*reply));
    (*reply)[ipc::kPaletteLight] = false;
    colors["scrim"] = "#zzzzzz";
    TEST_CHECK(!ipc::parsePalette(*reply));
    colors.erase("scrim");
    TEST_CHECK(!ipc::parsePalette(*reply));
    TEST_CHECK(!ipc::parsePalette(nullptr));
  }

  auto query(const std::string& socket, const json& snapshot) {
    IpcService commands;
    commands.bindRequest(ipc::cmd::lockAppearance, [&](const json&) -> IpcService::Result { return snapshot; });
    pollen::desktop::DesktopIpcServer server(socket, commands);
    TEST_CHECK(server.start());
    std::jthread loop([&](const std::stop_token& stop) {
      std::vector<pollfd> fds;
      while (!stop.stop_requested()) {
        fds.clear();
        server.addPollFds(fds);
        if (poll(fds.data(), fds.size(), 10) < 0) {
          TEST_CHECK(errno == EINTR);
          continue;
        }
        server.dispatchPoll(fds, 0);
      }
    });
    return ipc::lockAppearance(socket, soon());
  }
} // namespace

void checkLockAppearance(ConfigService& config, const std::filesystem::path& root) {
  checkPalette(config);
  const auto socket = (root / "appearance.sock").string();
  TEST_CHECK(!ipc::lockAppearance(socket, soon()) && !ipc::themePalette(socket, soon()));
  const auto base = root / "config/pollen/appearance.toml";
  ipc_test::writeFile(base, R"(
[shell]
time_format = "%T"
date_format = "%F"
password_style = "random"
corner_radius_scale = 0.5
[shell.panel]
transparency_mode = "glass"
[shell.material]
compositor_blur = false
[wallpaper.default]
path = "color:#123456"
[wallpaper.monitors.DP-1]
path = "~/My wallpaper.png"
[wallpaper.monitor.DP-2]
enabled = false
)");
  config.forceReload();
  WaylandOutput outputs[3];
  outputs[0].connectorName = "DP-1";
  outputs[1].connectorName = "DP-2";
  outputs[2].connectorName = "DP-3";
  auto snapshot = wallpaper::lockAppearance(config, outputs);
  TEST_CHECK(snapshot.size() == 8 && !snapshot.contains("shell"));
  auto reply = query(socket, snapshot);
  TEST_CHECK(reply && reply->timeFormat == "%T" && reply->dateFormat == "%F" && reply->passwordStyle == "random");
  TEST_CHECK(reply->defaultPath == "color:#123456" && reply->wallpapers.at("DP-3") == reply->defaultPath);
  TEST_CHECK(reply->wallpapers.at("DP-1") == (root / "My wallpaper.png").string());
  TEST_CHECK(reply->wallpapers.at("DP-2").empty());

  TEST_CHECK(reply->cornerRadiusScale == 0.5F);
  TEST_CHECK(reply->panel.opacity == detachedPanelBackgroundOpacityForTransparencyMode(PanelTransparencyMode::Glass));
  TEST_CHECK(!reply->panel.blur);
  auto legacy = snapshot;
  legacy.erase(ipc::appearance::panelOpacity);
  legacy.erase(ipc::appearance::panelBlur);
  const auto oldReply = query(socket, legacy);
  TEST_CHECK(oldReply && oldReply->panel.opacity == 1.0F);
  legacy[ipc::appearance::panelOpacity] = 1.1;
  TEST_CHECK(!query(socket, legacy));
  snapshot.erase(ipc::appearance::cornerRadiusScale);
  reply = query(socket, snapshot);
  TEST_CHECK(reply && reply->cornerRadiusScale == 1.0F);
  auto& scale = snapshot[ipc::appearance::cornerRadiusScale];
  scale = "bad";
  TEST_CHECK(!query(socket, snapshot));
  scale = 2.5;
  TEST_CHECK(!query(socket, snapshot));
  scale = 0.0;
  reply = query(socket, snapshot);
  TEST_CHECK(reply && reply->cornerRadiusScale == 0.0F);

  auto& path = snapshot.at("wallpapers").at("DP-1");
  path = 1;
  TEST_CHECK(!query(socket, snapshot));
  path = std::string("/ab\0c", 5);
  TEST_CHECK(!query(socket, snapshot));
  path = "";
  snapshot["password_style"] = "reveal";
  TEST_CHECK(!query(socket, snapshot));

  ipc_test::writeFile(base, "[wallpaper]\nenabled = false\n[wallpaper.default]\npath = 'color:#123456'\n");
  config.forceReload();
  reply = query(socket, wallpaper::lockAppearance(config, outputs));
  TEST_CHECK(reply && reply->defaultPath.empty() && reply->wallpapers.empty() && reply->passwordStyle == "default");
  TEST_CHECK(std::filesystem::remove(base));
  config.forceReload();
}
