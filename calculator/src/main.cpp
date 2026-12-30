#include "core/application_identity.h"
#include "core/deferred_call.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "i18n/i18n.h"
#include "palette_watcher.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/config_keys.h"
#include "pollen-desktop-ipc/fonts.h"
#include "render/gl_shared_context.h"
#include "render/render_context.h"
#include "render/text/font_family.h"
#include "ui/controls/input.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "ui/toml_palette.h"
#include "wayland/clipboard.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"
#include "window.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <iostream>
#include <poll.h>
#include <stdexcept>
#include <wayland-client.h>

namespace {
  namespace ipc = pollen::desktop::ipc;

  auto deadline() { return std::chrono::steady_clock::now() + std::chrono::milliseconds(150); }

  void applyAppearance(RenderContext& render, const std::string& socket) {
    namespace fonts = ipc::fonts;
    auto config = ipc::configDump(socket, deadline());
    if (!config) {
      return;
    }
    try {
      const auto& shell = config->at(ipc::configKey::effective).at(ipc::configKey::shell);
      const auto& font = shell.at(ipc::configKey::font);
      const auto& system = config->at(fonts::system);
      auto family = [&](const char* key) {
        auto name = font.value(key, "");
        return name.empty() ? system.value(key, "") : name;
      };
      render.setTextFontFamily(family(fonts::family), family(fonts::monospace));
      const auto points = std::clamp(font.value(fonts::size, fonts::defaultSize), fonts::minSize, fonts::maxSize);
      render.setTextScale(static_cast<float>(text::pixelsFromPoints(points)) / Style::fontSizeBody);
      Style::setCornerRadiusScale(shell.value(ipc::appearance::cornerRadiusScale, 1.F));
      Style::setButtonBordersEnabled(shell.value(ipc::appearance::buttonBorders, true));
    } catch (const nlohmann::json::exception&) {
      // Older desktops may not supply the font settings.
    }
  }

  void run(WaylandConnection& connection, RenderContext& render, TextInputService& input) {
    auto* display = connection.display();
    auto& clipboard = connection.extension<pollen::Clipboard>();
    const auto socket = ipc::socketPath();
    ipc::Subscription subscription;
    if (!socket.empty()) {
      subscription.start(socket);
      applyAppearance(render, socket);
    }
    calc::PaletteWatcher colors;
    calc::Window window(connection, render, input);
    auto refreshColors = paletteChanged().connect([&window] { window.refresh(); });
    while (window.running()) {
      if (wl_display_dispatch_pending(display) < 0) {
        throw std::runtime_error("Wayland dispatch failed");
      }
      DeferredCall::drainWakeFd();
      for (auto& task : DeferredCall::takePending()) {
        task();
      }
      TimerManager::instance().tick();
      connection.repeatTick();
      Surface::drainPendingFrameWork();
      Surface::drainPendingRenders();
      if (!window.running()) {
        break;
      }
      if (wl_display_prepare_read(display) != 0) {
        continue;
      }
      std::vector<pollfd> fds{
          {wl_display_get_fd(display), POLLIN, 0},
          {DeferredCall::wakeFd(), POLLIN, 0},
          {subscription.fd(), POLLIN, 0},
          {colors.fd(), POLLIN, 0}
      };
      const auto clipboardFds = clipboard.addPollFds(fds);
      if (wl_display_flush(display) < 0) {
        if (errno != EAGAIN) {
          wl_display_cancel_read(display);
          throw std::runtime_error("Wayland flush failed");
        }
        fds[0].events |= POLLOUT;
      }
      int timeout = Surface::hasPendingFrameWork() || Surface::hasPendingRenders() ? 0 : -1;
      for (const int t :
           {TimerManager::instance().pollTimeoutMs(), connection.repeatPollTimeoutMs(), clipboard.pollTimeoutMs()}) {
        if (t >= 0 && (timeout < 0 || t < timeout)) {
          timeout = t;
        }
      }
      if (poll(fds.data(), fds.size(), timeout) < 0) {
        const int error = errno;
        wl_display_cancel_read(display);
        if (error == EINTR) {
          continue;
        }
        throw std::runtime_error("Event polling failed");
      }
      if (fds[0].revents & POLLIN) {
        if (wl_display_read_events(display) < 0) {
          throw std::runtime_error("Wayland connection lost");
        }
      } else {
        wl_display_cancel_read(display);
      }
      if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
        throw std::runtime_error("Wayland connection closed");
      }
      clipboard.dispatch(fds, clipboardFds);
      if (fds[2].revents && subscription.drain().config) {
        applyAppearance(render, socket);
        window.refresh();
      }
      if (fds[3].revents & POLLIN) {
        colors.dispatch();
      }
    }
  }
} // namespace

int main(int argc, char** argv) {
  try {
    setApplicationIdentity({.name = "pollen-calc", .envPrefix = "POLLEN_CALC"});
    if (argc > 1) {
      if (argc == 2 && std::string_view(argv[1]) == "--version") {
        std::cout << "pollen-calc " POLLEN_VERSION "\n";
        return 0;
      }
      std::cout << "Usage: pollen-calc [--help | --version]\n";
      return argc == 2 && std::string_view(argv[1]) == "--help" ? 0 : 1;
    }
    std::signal(SIGPIPE, SIG_IGN);
    i18n::Service::instance().init();
    setPalette(ui::defaultDarkPalette());
    Input::setValidateKeyMatcher([](auto key, auto mods) { return !mods && KeySymbol::isEnter(key); });
    KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto key, auto mods) {
      return !mods && KeySymbol::isEnterOrSpace(key);
    });
    KeybindMatcher::setMatcher(KeybindAction::Left, [](auto key, auto mods) {
      return !mods && KeySymbol::isLeft(key);
    });
    KeybindMatcher::setMatcher(KeybindAction::Right, [](auto key, auto mods) {
      return !mods && KeySymbol::isRight(key);
    });
    WaylandConnection connection;
    if (!connection.connect()) {
      throw std::runtime_error("Cannot connect to a Wayland compositor");
    }
    GlSharedContext shared;
    shared.initialize(connection.display());
    RenderContext render;
    render.initialize(shared);
    TextInputService input;
    connection.setTextInputService(&input);
    run(connection, render, input);
    connection.setTextInputService(nullptr);
  } catch (const std::exception& e) {
    std::cerr << "pollen-calc: " << e.what() << '\n';
    return 1;
  }
}
