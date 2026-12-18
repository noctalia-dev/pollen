#include "catalog/palettes.h"
#include "core/application_identity.h"
#include "core/deferred_call.h"
#include "core/files/resource_paths.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/timer_manager.h"
#include "core/ui_strings.h"
#include "i18n/i18n.h"
#include "render/codecs/codecs.h"
#include "render/core/async_texture_cache.h"
#include "render/gl_shared_context.h"
#include "render/render_context.h"
#include "ui/controls/input.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"
#include "window/platform/clipboard.h"
#include "window/settings_window.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <fstream>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <stdexcept>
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

  Palette loadPalette(const json& data, bool light, std::string_view name) {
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
    p.hover = color(ColorRole::Hover);
    p.onHover = color(ColorRole::OnHover);
    for (const auto& scheme : pollen::schemes) {
      if (scheme.name != name) {
        continue;
      }
      const auto& preset = light ? scheme.light : scheme.dark;
      p.primary = rgbHex(preset.primary);
      p.onPrimary = rgbHex(preset.onPrimary);
      p.secondary = rgbHex(preset.secondary);
      p.onSecondary = rgbHex(preset.onSecondary);
      p.tertiary = rgbHex(preset.tertiary);
      p.onTertiary = rgbHex(preset.onTertiary);
      p.surface = rgbHex(preset.surface);
      p.onSurface = rgbHex(preset.onSurface);
      p.surfaceContainer = rgbHex(preset.surfaceContainer);
      p.onSurfaceVariant = rgbHex(preset.onSurfaceVariant);
      p.outlineVariant = rgbHex(preset.outlineVariant);
      p.hover = lerpColor(p.primary, p.onSurface, .12F);
      p.onHover = p.onPrimary;
      break;
    }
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
                     "Other changes last until the window closes.\n\nPages:\n";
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
    i18n::Service::instance().init();
    setUiStrings({
        .keyName = keyNameLabel,
        .selectPlaceholder = [] { return i18n::tr("ui.controls.select.placeholder"); },
    });
    pollen::Location initial{"personal", {}};
    if (!initialPage.empty()) {
      const auto& page = pollen::page(initialPage);
      initial = {page.domain, page.id};
    }
    std::ifstream paletteFile(paths::assetPath("pollen.json"));
    if (!paletteFile) {
      throw std::runtime_error("Cannot open pollen.json");
    }
    const json colors = json::parse(paletteFile);
    auto theme = [&](bool light, std::string_view name) {
      setResolvedThemeLight(light);
      setPalette(loadPalette(colors, light, name));
    };
    theme(false, "Pollen");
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
    Style::setInputBordersEnabled(true);
    Style::setButtonBordersEnabled(true);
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
    render.setTextFontFamily("Inter");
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
      loop(connection, window, images);
    }
    connection.setTextInputService(nullptr);
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "pollen-settings: " << e.what() << '\n';
    return 1;
  }
}
