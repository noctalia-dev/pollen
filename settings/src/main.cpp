#include "core/application_identity.h"
#include "core/deferred_call.h"
#include "core/files/resource_paths.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/timer_manager.h"
#include "palettes.h"
#include "render/codecs/codecs.h"
#include "render/core/async_texture_cache.h"
#include "render/gl_shared_context.h"
#include "render/render_context.h"
#include "settings_window.h"
#include "ui/controls/input.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/text_input_service.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <stdexcept>
#include <vector>
#include <wayland-client.h>

namespace {
  using nlohmann::json;

  Palette loadPalette(const json& data, bool light, std::string_view name) {
    const auto& j = data.at(light ? "light" : "dark");
    auto color = [&](const char* key) { return hex(j.at(key).get<std::string>()); };
    Palette p;
    p.primary = color("primary");
    p.onPrimary = color("on_primary");
    p.secondary = color("secondary");
    p.onSecondary = color("on_secondary");
    p.tertiary = color("tertiary");
    p.onTertiary = color("on_tertiary");
    p.error = color("error");
    p.onError = color("on_error");
    p.surface = color("surface");
    p.onSurface = color("on_surface");
    p.surfaceContainer = color("surface_container");
    p.onSurfaceVariant = color("on_surface_variant");
    p.outlineVariant = color("outline_variant");
    p.shadow = color("shadow");
    p.hover = color("hover");
    p.onHover = color("on_hover");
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
      if (wl_display_flush(display) < 0) {
        if (errno == EAGAIN) {
          fds[0].events |= POLLOUT;
        } else {
          wl_display_cancel_read(display);
          throw std::runtime_error("Wayland flush failed");
        }
      }
      int timeout = -1;
      for (const int t : {TimerManager::instance().pollTimeoutMs(), connection.repeatPollTimeoutMs()}) {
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
      images.dispatch(fds, imageFds);
      if (fds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
        throw std::runtime_error("Wayland connection closed");
      }
    }
  }
} // namespace

int main(int argc, char** argv) {
  try {
    pollen::Location initial{"personal", {}};
    for (int i = 1; i < argc; ++i) {
      const std::string_view arg = argv[i];
      if (arg == "--help") {
        std::cout << "Usage: pollen-settings [--page PAGE]\n"
                     "Native interactive settings prototype. No settings are written.\n\nPages:\n";
        for (const auto& p : pollen::pages()) {
          std::cout << "  " << p.id << " — " << p.title << '\n';
        }
        return 0;
      }
      if (arg == "--version") {
        std::cout << "pollen-settings 0.1.0\n";
        return 0;
      }
      if (arg == "--page" && i + 1 < argc) {
        const auto& page = pollen::page(argv[++i]);
        initial = {page.domain, page.id};
      } else {
        throw std::runtime_error("Unknown option; use --help");
      }
    }
    setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
    // Build-tree and installed packages have separate explicit asset roots.
    const auto exe = std::filesystem::canonical("/proc/self/exe");
    const bool inBuild = std::filesystem::exists(exe.parent_path() / "meson-info");
    std::filesystem::path app = inBuild ? POLLEN_SOURCE_ASSETS : POLLEN_INSTALL_ASSETS;
    std::filesystem::path lib = inBuild ? POLLEN_LIBRARY_ASSETS : POLLEN_INSTALL_ASSETS;
    if (const char* dir = std::getenv("POLLEN_SETTINGS_APP_ASSETS_DIR")) {
      app = dir;
    }
    if (const char* dir = std::getenv("POLLEN_SETTINGS_LIBRARY_ASSETS_DIR")) {
      lib = dir;
    }
    paths::setAssetRoots({app, lib});
    std::ifstream paletteFile(paths::assetPath("Pollen.json"));
    if (!paletteFile) {
      throw std::runtime_error("Cannot open Pollen.json");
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
