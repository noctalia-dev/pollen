#include "app/settings_window.h"
#include "core/application_identity.h"
#include "core/deferred_call.h"
#include "core/files/resource_paths.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "core/timer_manager.h"
#include "core/ui_strings.h"
#include "i18n/i18n.h"
#include "platform/clipboard.h"
#include "platform/single_instance.h"
#include "pollen-desktop-ipc/widget_link.h"
#include "render/codecs/codecs.h"
#include "render/core/async_texture_cache.h"
#include "render/gl_shared_context.h"
#include "render/render_context.h"
#include "ui/controls/input.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <stdexcept>
#include <utility>
#include <vector>
#include <wayland-client.h>

namespace {
  using nlohmann::json;

  std::string keyNameLabel(std::string_view name) {
    static const std::map<std::string_view, std::string_view> names{
        {"Return", "enter"},
        {"KP_Enter", "numpad-enter"},
        {"space", "space"},
        {"Prior", "page-up"},
        {"Next", "page-down"},
        {"Escape", "escape"},
        {"Tab", "tab"},
        {"ISO_Left_Tab", "tab"},
        {"BackSpace", "backspace"},
        {"Delete", "delete"},
        {"Insert", "insert"},
        {"Home", "home"},
        {"End", "end"},
        {"Left", "left"},
        {"Right", "right"},
        {"Up", "up"},
        {"Down", "down"},
    };
    const auto it = names.find(name);
    if (it == names.end()) {
      return {};
    }
    return i18n::tr("ui.controls.key-names." + std::string(it->second));
  }

  Palette loadPalette(const json& data, bool light) {
    const auto& j = data.at(light ? "light" : "dark");
    auto color = [&](ColorRole role) { return hex(j.at(colorRoleToken(role)).get<std::string>()); };
    Palette p;
    p.primary = color(ColorRole::Primary);
    p.onPrimary = color(ColorRole::OnPrimary);
    p.secondary = color(ColorRole::Secondary);
    p.onSecondary = color(ColorRole::OnSecondary);
    p.tertiary = color(ColorRole::Tertiary);
    p.onTertiary = color(ColorRole::OnTertiary);
    p.error = color(ColorRole::Error);
    p.onError = color(ColorRole::OnError);
    p.surface = color(ColorRole::Surface);
    p.onSurface = color(ColorRole::OnSurface);
    p.surfaceContainer = color(ColorRole::SurfaceContainer);
    p.onSurfaceVariant = color(ColorRole::OnSurfaceVariant);
    p.outlineVariant = color(ColorRole::OutlineVariant);
    p.shadow = color(ColorRole::Shadow);
    p.surfaceContainerLow = lerpColor(p.surface, p.surfaceContainer, .50F);
    p.surfaceContainerHigh = lerpColor(p.surfaceContainer, p.onSurface, .08F);
    p.surfaceContainerHighest = lerpColor(p.surfaceContainer, p.onSurface, .15F);
    p.primaryContainer = lerpColor(p.surface, p.primary, light ? .11F : .095F);
    p.onPrimaryContainer = light ? p.primary : p.tertiary;
    p.secondaryContainer = lerpColor(p.surface, p.secondary, .16F);
    p.onSecondaryContainer = p.onSurface;
    p.tertiaryContainer = lerpColor(p.surface, p.tertiary, .15F);
    p.onTertiaryContainer = p.onSurface;
    p.errorContainer = lerpColor(p.surface, p.error, .2F);
    p.onErrorContainer = p.onSurface;
    p.scrim = rgba(0, 0, 0, .55F);
    return p;
  }

  // The palette pollen-desktop is showing: {"light": bool, "colors": {token: "#RRGGBBAA"}} for every role.
  std::optional<Palette> desktopPalette(const json& reply) {
    if (!reply.is_object()
        || !reply.contains("light")
        || !reply["light"].is_boolean()
        || !reply.contains("colors")
        || !reply["colors"].is_object()) {
      return std::nullopt;
    }
    const auto& colors = reply["colors"];
    Palette p;
    for (const auto& [role, token] : kColorRoleTokens) {
      const auto it = colors.find(token);
      if (it == colors.end() || !it->is_string() || !tryParseHexColor(it->get<std::string>(), colorForRole(p, role))) {
        return std::nullopt;
      }
    }
    return p;
  }

  void loop(WaylandConnection& connection, pollen::SettingsWindow& window, AsyncTextureCache& images) {
    auto* display = connection.display();
    auto& clipboard = connection.extension<pollen::Clipboard>();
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
      std::vector<pollfd> fds{{wl_display_get_fd(display), POLLIN, 0}, {DeferredCall::wakeFd(), POLLIN, 0}};
      const auto imageFds = images.addPollFds(fds);
      const auto clipboardFds = clipboard.addPollFds(fds);
      const auto eventIndex = fds.size();
      fds.push_back({window.desktopEventFd(), POLLIN, 0});
      if (wl_display_flush(display) < 0) {
        if (errno == EAGAIN) {
          fds[0].events |= POLLOUT;
        } else {
          wl_display_cancel_read(display);
          throw std::runtime_error("Wayland flush failed");
        }
      }
      int timeout = -1;
      for (const int t :
           {TimerManager::instance().pollTimeoutMs(), connection.repeatPollTimeoutMs(), clipboard.pollTimeoutMs()}) {
        if (t >= 0) {
          timeout = timeout < 0 ? t : std::min(timeout, t);
        }
      }
      if (Surface::hasPendingFrameWork() || Surface::hasPendingRenders()) {
        timeout = 0;
      }
      const int result = poll(fds.data(), fds.size(), timeout);
      if (result < 0) {
        wl_display_cancel_read(display);
        if (errno == EINTR) {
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
      if (fds[eventIndex].revents) {
        window.processDesktopEvents();
      }
      clipboard.dispatch(fds, clipboardFds);
      images.dispatch(fds, imageFds);
      if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
        throw std::runtime_error("Wayland connection closed");
      }
    }
  }
} // namespace

int main(int argc, char** argv) {
  try {
    setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
    std::string_view initialPage;
    for (int i = 1; i < argc; ++i) {
      const std::string_view arg = argv[i];
      if (arg == "--help") {
        i18n::Service::instance().init();
        std::cout << "Usage: pollen-settings [--page PAGE]\n"
                     "Start Umbriel with --overrides <file> to save compositor settings.\n"
                     "Run pollen-desktop to edit desktop settings.\n\nPages:\n";
        for (const auto& p : pollen::pages()) {
          std::cout << "  " << p.id << " — " << p.title() << '\n';
        }
        return 0;
      }
      if (arg == "--version") {
        std::cout << "pollen-settings " POLLEN_VERSION "\n";
        return 0;
      }
      if (arg == "--page" && i + 1 < argc) {
        initialPage = argv[++i];
      } else {
        throw std::runtime_error("Unknown option; use --help");
      }
    }
    const char* token = std::getenv("XDG_ACTIVATION_TOKEN");
    if (token == nullptr) {
      token = std::getenv("DESKTOP_STARTUP_ID");
    }
    pollen::SingleInstance instance;
    if (!instance.claim(pollen::kSettingsAppId, std::string(initialPage), token != nullptr ? token : "")) {
      return 0;
    }
    i18n::Service::instance().init();
    setUiStrings({
        .keyName = keyNameLabel,
        .selectPlaceholder = [] { return i18n::tr("ui.controls.select.placeholder"); },
        .copyColor = [] { return i18n::tr("ui.controls.color-picker.copy"); },
    });
    pollen::Location initial{"personal", {}};
    auto widget = pollen::desktop::ipc::WidgetLink::parse(initialPage);
    if (!initialPage.empty()) {
      if (const auto* page = pollen::findPage(widget ? "bars" : initialPage)) {
        initial = {page->domain, page->id};
      } else {
        logWarn("settings", "Unknown --page '{}'; opening default page", initialPage);
      }
    }
    std::ifstream paletteFile(paths::assetPath("pollen.json"));
    if (!paletteFile) {
      throw std::runtime_error("Cannot open pollen.json");
    }
    const json colors = json::parse(paletteFile);
    auto theme = [&](bool light, const json& desktop) {
      if (auto p = desktopPalette(desktop)) {
        setResolvedThemeLight(desktop["light"].get<bool>());
        setPalette(*p);
      } else {
        setResolvedThemeLight(light);
        setPalette(loadPalette(colors, light));
      }
    };
    theme(false, nullptr);
    KeybindMatcher::setMatcher(KeybindAction::Validate, [](auto key, auto mods) {
      return !mods && KeySymbol::isEnterOrSpace(key);
    });
    KeybindMatcher::setMatcher(KeybindAction::Cancel, [](auto key, auto mods) {
      return !mods && KeySymbol::isEscape(key);
    });
    KeybindMatcher::setMatcher(KeybindAction::Down, [](auto key, auto mods) {
      return !mods && KeySymbol::isDown(key);
    });
    KeybindMatcher::setMatcher(KeybindAction::Up, [](auto key, auto mods) { return !mods && KeySymbol::isUp(key); });
    KeybindMatcher::setMatcher(KeybindAction::Left, [](auto key, auto mods) {
      return !mods && KeySymbol::isLeft(key);
    });
    KeybindMatcher::setMatcher(KeybindAction::Right, [](auto key, auto mods) {
      return !mods && KeySymbol::isRight(key);
    });
    Input::setValidateKeyMatcher([](std::uint32_t key, std::uint32_t modifiers) {
      return modifiers == 0 && KeySymbol::isEnter(key);
    });
    // A clipboard reader can close its pipe before we finish writing.
    std::signal(SIGPIPE, SIG_IGN);
    WaylandConnection connection;
    if (!connection.connect()) {
      throw std::runtime_error("Cannot connect to a Wayland compositor");
    }
    GlSharedContext shared;
    shared.initialize(connection.display());
    RenderContext render;
    render.initialize(shared);
    codecs::installImageDecoder();
    AsyncTextureCache images;
    images.initialize(&shared);
    render.setAsyncTextureCache(&images);
    TextInputService textInput;
    connection.setTextInputService(&textInput);
    {
      pollen::SettingsWindow window(connection, render, textInput, theme);
      if (!window.open(1120, 780, initial)) {
        throw std::runtime_error("Could not open settings window");
      }
      if (widget) {
        window.openWidget(std::move(*widget));
      }
      instance.onActivate = [&window](const std::string& page, const std::string& activationToken) {
        window.present(page, activationToken);
      };
      loop(connection, window, images);
    }
    connection.setTextInputService(nullptr);
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "pollen-settings: " << e.what() << '\n';
    return 1;
  }
}
