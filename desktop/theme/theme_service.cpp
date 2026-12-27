#include "theme/theme_service.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "core/scoped_timer.h"
#include "ipc/ipc_service.h"
#include "pollen-desktop-ipc/community_palettes_json.h"
#include "pollen-desktop-ipc/palette.h"
#include "render/core/color.h"
#include "shell/app_icon_colorization_settings.h"
#include "system/day_night_schedule.h"
#include "system/process/process.h"
#include "theme/builtin_palettes.h"
#include "theme/community_palettes.h"
#include "theme/custom_palettes.h"
#include "theme/fixed_palette.h"
#include "theme/json_output.h"
#include "theme/scheme.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace pollen::desktop::theme {

  namespace {

    constexpr auto kLog = Logger("theme");

    constexpr float kTransitionDurationMs = 400.0F;
    constexpr std::chrono::milliseconds kTransitionTick{8};

    constexpr std::string_view modeName(ThemeMode mode, bool night) {
      return mode == ThemeMode::Light || (mode == ThemeMode::Auto && !night) ? "light" : "dark";
    }

    std::string_view colorSchemeValue(const ThemeConfig& theme) {
      switch (theme.source) {
      case PaletteSource::Builtin:
        return theme.builtinPalette;
      case PaletteSource::Wallpaper:
        return theme.wallpaperScheme;
      case PaletteSource::Community:
        return theme.communityPalette;
      case PaletteSource::Custom:
        return theme.customPalette;
      }
      return theme.builtinPalette;
    }

  } // namespace

  ThemeService::ThemeService(ConfigService& config, HttpClient& http) : m_config(config), m_communityPalettes(http) {}

  ThemeService::~ThemeService() {
    m_alive.reset();
    {
      std::scoped_lock lock(m_workerMutex);
      m_shutdown = true;
      m_queued.reset();
    }
    m_workerCv.notify_one();
    if (m_worker.joinable()) {
      m_worker.join();
    }
  }

  void ThemeService::apply() {
    updateCommunityPalette();
    resolveAndSet(/*animate=*/false);
  }

  void ThemeService::onConfigReload() {
    updateCommunityPalette();
    resolveAndSet(/*animate=*/true);
  }

  void ThemeService::updateCommunityPalette() {
    const auto& config = m_config.config();
    const auto& name = config.theme.communityPalette;
    if (config.theme.source != PaletteSource::Community
        || config.shell.offlineMode
        || name.empty()
        || name == m_communityDownload
        || name == m_communityUpdated) {
      return;
    }
    m_communityDownload = name;
    m_communityPalettes.download(name, [this, alive = std::weak_ptr(m_alive), name](bool success) {
      if (alive.expired() || m_communityDownload != name) {
        return;
      }
      m_communityDownload.clear();
      if (success) {
        m_communityUpdated = name;
      }
      resolveAndSet(/*animate=*/true);
    });
  }

  void ThemeService::onWallpaperChange() { resolveAndSet(/*animate=*/true); }

  void ThemeService::onAutoSchemeChanged() {
    if (hasAutoMode()) {
      resolveAndSet(/*animate=*/true);
    }
  }

  void ThemeService::setAutoCoordinates(std::optional<double> latitude, std::optional<double> longitude) {
    if (latitude.has_value() && !std::isfinite(*latitude)) {
      latitude.reset();
    }
    if (longitude.has_value() && !std::isfinite(*longitude)) {
      longitude.reset();
    }
    if (m_autoLatitude == latitude && m_autoLongitude == longitude) {
      return;
    }
    m_autoLatitude = latitude;
    m_autoLongitude = longitude;
    if (hasAutoMode()) {
      resolveAndSet(/*animate=*/true);
    }
  }

  void ThemeService::toggleLightDark() { m_config.setThemeMode(m_isLightMode ? ThemeMode::Dark : ThemeMode::Light); }

  void ThemeService::cycleMode() {
    ThemeMode next = ThemeMode::Dark;
    switch (configuredMode()) {
    case ThemeMode::Dark:
      next = ThemeMode::Light;
      break;
    case ThemeMode::Light:
      next = ThemeMode::Auto;
      break;
    case ThemeMode::Auto:
      next = ThemeMode::Dark;
      break;
    }
    m_config.setThemeMode(next);
  }

  ThemeMode ThemeService::configuredMode() const noexcept { return m_config.config().theme.mode; }

  bool ThemeService::isLightMode() const noexcept { return m_isShellLightMode; }

  std::map<std::string, std::string> ThemeService::resolvedColors() const {
    // The live palette is mid-fade during a transition. Publish its destination.
    const Palette& target = m_transitionAnimId != 0 ? m_targetPalette : palette;
    std::map<std::string, std::string> colors;
    for (const auto& [role, token] : kColorRoleTokens) {
      colors[std::string(token)] = formatRgbaHex(colorForRole(target, role));
    }
    return colors;
  }

  std::string_view ThemeService::resolvedShellMode() const noexcept { return m_isShellLightMode ? "light" : "dark"; }

  std::string_view ThemeService::resolvedMode() const noexcept { return m_isLightMode ? "light" : "dark"; }

  void ThemeService::setChangeCallback(ChangeCallback callback) { m_changeCallback = std::move(callback); }

  void ThemeService::setResolvedCallback(ResolvedCallback callback) { m_resolvedCallback = std::move(callback); }

  void ThemeService::queueResolvedCallback(const GeneratedPalette& generated, std::string_view mode) {
    if (!m_resolvedCallback) {
      return;
    }
    m_pendingResolvedPalette = generated;
    m_pendingResolvedMode = std::string(mode);
    ++m_resolvedCallbackGeneration;
  }

  void ThemeService::flushResolvedCallback(bool defer) {
    if (!m_resolvedCallback || !m_pendingResolvedPalette.has_value()) {
      return;
    }

    GeneratedPalette generated = std::move(*m_pendingResolvedPalette);
    std::string mode = std::move(m_pendingResolvedMode);
    const std::uint64_t generation = m_resolvedCallbackGeneration;
    m_pendingResolvedPalette.reset();
    m_pendingResolvedMode.clear();

    if (defer) {
      DeferredCall::callLater([this, generation, generated = std::move(generated), mode = std::move(mode)] mutable {
        if (generation == m_resolvedCallbackGeneration && m_resolvedCallback) {
          m_resolvedCallback(generated, mode);
        }
      });
      return;
    }

    m_resolvedCallback(generated, mode);
  }

  ThemeService::PaletteKey
  ThemeService::paletteKey(const ConfigService& config, std::string_view communityDownload, const PaletteKey* cached) {
    const auto& cfg = config.config().theme;
    PaletteKey key;
    key.pureBlack = cfg.pureBlackDark;
    key.highContrast = config.config().accessibility.highContrast;
    if (findBuiltinPalette(cfg.builtinPalette)) {
      key.name = cfg.builtinPalette;
    }
    std::string name;
    std::filesystem::path path;
    switch (cfg.source) {
    case PaletteSource::Builtin:
      return key;
    case PaletteSource::Wallpaper:
      name = config.wallpaper().palettePath();
      path = name;
      break;
    case PaletteSource::Community:
      name = cfg.communityPalette;
      path = communityPalettePath(name);
      break;
    case PaletteSource::Custom:
      name = cfg.customPalette;
      path = customPalettePath(name);
      break;
    }
    if (name.empty()) {
      return key;
    }
    std::error_code ec;
    const auto modified = std::filesystem::last_write_time(path, ec);
    if (ec) {
      if (cfg.source == PaletteSource::Community && communityDownload == name) {
        // Keep the current colors until the download ends instead of flashing the built-in palette.
        if (cached) {
          auto current = *cached;
          current.pureBlack = key.pureBlack;
          current.highContrast = key.highContrast;
          return current;
        }
        return key;
      }
      kLog.warn("cannot read theme source '{}': {}", name, ec.message());
      return key;
    }
    key.source = cfg.source;
    key.name = name;
    key.modified = modified;
    if (cfg.source == PaletteSource::Wallpaper) {
      key.scheme = schemeFromString(cfg.wallpaperScheme).value_or(Scheme::Content);
      key.standardTerminal = cfg.terminalColors == TerminalColors::Standard;
    }
    return key;
  }

  std::vector<std::string> ThemeService::paletteCommand(const PaletteKey& key) {
    std::vector<std::string> args{process::resolveSiblingExecutable("pollen-theme"), "--both"};
    if (key.source == PaletteSource::Wallpaper) {
      args.insert(args.end(), {key.name, "--scheme", std::string(schemeToString(key.scheme))});
      if (key.standardTerminal) {
        args.insert(args.end(), {"--terminal-colors", "standard"});
      }
    } else {
      const auto* flag = key.source == PaletteSource::Custom ? "--custom"
          : key.source == PaletteSource::Community           ? "--community"
                                                             : "--builtin";
      args.insert(args.end(), {flag, key.name});
    }
    if (key.pureBlack) {
      args.emplace_back("--pure-black");
    }
    if (key.highContrast) {
      args.emplace_back("--high-contrast");
    }
    return args;
  }

  void ThemeService::renderLoginTemplate(const ConfigService& config, const char* id) {
    const auto mode = config.config().theme.mode;
    const bool night = mode == ThemeMode::Auto && day_night_schedule::evaluate(config.config().location, {}, {}).night;
    auto args = paletteCommand(paletteKey(config));
    args.insert(
        args.end(), {"--default-mode", std::string(modeName(mode, night)), "--apply-templates", "--builtin-id", id}
    );
    // Keep login bounded. Desktop retries with its normal template pass after startup.
    const auto result = process::runSyncWithTimeoutAndOutputLimit(args, std::chrono::seconds(1), 256 * 1024);
    if (!result) {
      kLog.warn("Could not prepare the '{}' template at login (exit={}): {}", id, result.exitCode, result.err);
    }
  }

  std::optional<GeneratedPalette> ThemeService::generatePalette(const PaletteKey& key) {
    const auto args = paletteCommand(key);
    const auto res = process::runSyncWithTimeoutAndOutputLimit(args, std::chrono::seconds(10), 256 * 1024);
    if (!res || res.outTruncated) {
      kLog.warn(
          "pollen-theme failed for '{}' (exit={}, truncated={}): {}", key.name, res.exitCode, res.outTruncated, res.err
      );
      return std::nullopt;
    }
    const auto doc = nlohmann::json::parse(res.out, nullptr, false);
    auto generated = parseGeneratedPalette(doc);
    if (!generated) {
      kLog.warn("pollen-theme returned incomplete colors for '{}'", key.name);
      return std::nullopt;
    }
    return generated;
  }

  void ThemeService::requestPalette(const PaletteKey& key) {
    if (m_requested == key) {
      return;
    }
    m_requested = key;
    {
      std::scoped_lock lock(m_workerMutex);
      m_queued = key;
    }
    if (!m_worker.joinable()) {
      m_worker = std::thread([this] { paletteWorkerLoop(); });
    }
    m_workerCv.notify_one();
  }

  void ThemeService::paletteWorkerLoop() {
    const std::weak_ptr<bool> alive = m_alive;
    while (true) {
      PaletteKey key;
      {
        std::unique_lock lock(m_workerMutex);
        m_workerCv.wait(lock, [this] { return m_shutdown || m_queued.has_value(); });
        if (m_shutdown) {
          return;
        }
        key = std::move(*m_queued);
        m_queued.reset();
      }
      auto generated = generatePalette(key);
      DeferredCall::callLater([this, alive, key = std::move(key), generated = std::move(generated)] mutable {
        if (alive.expired() || m_requested != key) {
          return;
        }
        m_requested.reset();
        if (generated) {
          m_cachedKey = key;
          m_cachedPalette = std::move(generated);
        } else if (key.source != PaletteSource::Builtin) {
          m_failed = key;
        } else {
          return;
        }
        resolveAndSet(true);
      });
    }
  }

  void ThemeService::resolveAndSet(bool animate) {
    const auto& cfg = m_config.config().theme;
    // [theme].mode is the app-facing mode; the shell either follows it or runs its own.
    // Both resolve `auto` against one schedule evaluation.
    const bool night = hasAutoMode()
        && day_night_schedule::evaluate(m_config.config().location, m_autoLatitude, m_autoLongitude).night;
    const auto mode = modeName(cfg.mode, night);
    const auto shellMode = modeName(shellThemeMode(cfg), night);

    auto key = paletteKey(m_config, m_communityDownload, m_cachedPalette ? &m_cachedKey : nullptr);
    if (m_failed == key) {
      key = PaletteKey{
          .name = findBuiltinPalette(cfg.builtinPalette) ? cfg.builtinPalette : "Pollen",
          .pureBlack = key.pureBlack,
          .highContrast = key.highContrast
      };
    }
    if (!m_cachedPalette || m_cachedKey != key) {
      if (animate || key.source == PaletteSource::Wallpaper) {
        if (!animate) {
          // Show the default while the worker decodes the first wallpaper.
          if (const auto initial = generatePalette({})) {
            setPalette(mapGeneratedPaletteMode(initial->dark));
          }
        }
        requestPalette(key);
        rescheduleAutoTimer();
        return;
      }
      m_cachedPalette = generatePalette(key);
      if (!m_cachedPalette && key.source != PaletteSource::Builtin) {
        m_failed = key;
        resolveAndSet(false);
        return;
      }
      if (!m_cachedPalette) {
        kLog.error("unable to load the startup palette from pollen-theme");
        return;
      }
      m_cachedKey = std::move(key);
    }
    m_requested.reset();
    const auto target = mapGeneratedPaletteMode(shellMode == "light" ? m_cachedPalette->light : m_cachedPalette->dark);
    queueResolvedCallback(*m_cachedPalette, mode);
    m_isLightMode = mode == "light";
    m_isShellLightMode = shellMode == "light";

    if (animate) {
      setResolvedThemeLight(m_isShellLightMode);
      notifyShellAppIconColorizationChanged();
      startTransition(target);
    } else {
      if (m_transitionAnimId == 0 && palette == target) {
        flushResolvedCallback(/*defer=*/false);
        rescheduleAutoTimer();
        return;
      }
      if (m_transitionAnimId != 0) {
        m_animations.cancel(m_transitionAnimId);
        m_transitionAnimId = 0;
      }
      m_transitionTimer.stop();
      setResolvedThemeLight(m_isShellLightMode);
      notifyShellAppIconColorizationChanged();
      setPalette(target);
      if (m_changeCallback) {
        m_changeCallback();
      }
      flushResolvedCallback(/*defer=*/false);
    }
    rescheduleAutoTimer();
  }

  void ThemeService::rescheduleAutoTimer() {
    m_autoTimer.stop();
    if (!hasAutoMode()) {
      return;
    }
    constexpr auto kAutoRecheckInterval = std::chrono::minutes(1);
    const auto nextBoundary =
        day_night_schedule::evaluate(m_config.config().location, m_autoLatitude, m_autoLongitude).untilBoundary;
    const auto delay =
        std::min(nextBoundary, std::chrono::duration_cast<std::chrono::milliseconds>(kAutoRecheckInterval));
    m_autoTimer.start(delay, [this] { onAutoSchemeChanged(); });
  }

  bool ThemeService::hasAutoMode() const noexcept {
    const auto& theme = m_config.config().theme;
    return theme.mode == ThemeMode::Auto || shellThemeMode(theme) == ThemeMode::Auto;
  }

  void ThemeService::startTransition(const Palette& target) {
    if (m_transitionAnimId == 0 && palette == target) {
      flushResolvedCallback(/*defer=*/false);
      return;
    }
    if (m_transitionAnimId != 0 && m_targetPalette == target) {
      flushResolvedCallback(/*defer=*/true);
      return;
    }
    // Capture the currently-displayed palette (possibly mid-fade) so a new
    // transition starts from wherever the previous one had reached.
    if (m_transitionAnimId != 0) {
      m_animations.cancel(m_transitionAnimId);
      m_transitionAnimId = 0;
    }
    m_fromPalette = palette;
    m_targetPalette = target;
    m_transitionResolvedCallbackFlushed = false;
    m_transitionAnimId = m_animations.animate(
        0.0F, 1.0F, kTransitionDurationMs, Easing::EaseOutCubic,
        [this](float t) {
          setPalette(lerpPalette(m_fromPalette, m_targetPalette, t));
          if (m_changeCallback) {
            m_changeCallback();
          }
          if (!m_transitionResolvedCallbackFlushed) {
            m_transitionResolvedCallbackFlushed = true;
            flushResolvedCallback(/*defer=*/true);
          }
        },
        [this] { finishTransition(/*deferResolvedCallback=*/false); }
    );
    if (m_transitionAnimId == 0) {
      m_transitionTimer.stop();
      return;
    }
    m_transitionTimer.startRepeating(kTransitionTick, [this] { tickTransition(); });
  }

  void ThemeService::finishTransition(bool deferResolvedCallback) {
    m_transitionAnimId = 0;
    m_transitionTimer.stop();
    setPalette(m_targetPalette);
    if (m_changeCallback) {
      m_changeCallback();
    }
    flushResolvedCallback(deferResolvedCallback);
  }

  void ThemeService::tickTransition() {
    if (!m_animations.hasActive()) {
      m_transitionTimer.stop();
      return;
    }
    m_animations.tick(static_cast<float>(kTransitionTick.count()));
  }

  bool ThemeService::saveWallpaperPaletteAsCustom(std::string* paletteNameOut, std::string* errorOut) {
    auto fail = [errorOut](std::string message) {
      if (errorOut != nullptr) {
        *errorOut = std::move(message);
      }
      return false;
    };

    // The Settings export action belongs to the global wallpaper scheme shown in Appearance.
    const auto& cfg = m_config.config().theme;
    if (cfg.source != PaletteSource::Wallpaper) {
      return fail("palette source is not wallpaper");
    }

    auto key = paletteKey(m_config);
    if (key.source != PaletteSource::Wallpaper) {
      return fail("wallpaper unavailable");
    }
    // Export the base colors, not the display-only accessibility and dark surface transforms.
    key.pureBlack = false;
    key.highContrast = false;
    std::optional<GeneratedPalette> exported;
    if (!m_cachedPalette || m_cachedKey != key) {
      exported = generatePalette(key);
      if (!exported) {
        return fail("failed to generate palette from wallpaper");
      }
    }

    const std::string name = allocateCustomPaletteName(key.name, cfg.wallpaperScheme);
    if (name.empty()) {
      return fail("failed to allocate custom palette name");
    }

    if (!saveCustomPaletteFromGenerated(name, exported ? *exported : *m_cachedPalette, errorOut)) {
      return false;
    }

    if (!m_config.setThemeColorScheme(PaletteSource::Custom, name)) {
      return fail("failed to switch palette source to custom");
    }

    if (paletteNameOut != nullptr) {
      *paletteNameOut = name;
    }
    return true;
  }

  void ThemeService::setPalettesLoadedCallback(std::function<void()> callback) {
    m_palettesLoaded = std::move(callback);
    m_communityPalettes.setLoadedCallback(m_palettesLoaded);
  }

  const ipc::community::Catalog& ThemeService::communityCatalog() {
    static const ipc::community::Catalog kOffline{.state = ipc::community::State::Offline, .palettes = {}};
    return m_config.config().shell.offlineMode ? kOffline : m_communityPalettes.catalog();
  }

  const std::vector<ipc::community::Palette>& ThemeService::schemePreviews() {
    auto wallpaper = m_config.wallpaper().palettePath();
    if (wallpaper == m_previewedWallpaper) {
      return m_schemePreviews;
    }
    m_previewedWallpaper = wallpaper;
    m_schemePreviews.clear();
    if (wallpaper.empty() || wallpaper.starts_with("color:")) {
      return m_schemePreviews;
    }
    const std::vector<std::string> args{
        process::resolveSiblingExecutable("pollen-theme"), wallpaper, "--preview-schemes"
    };
    process::RunCallbacks callbacks;
    callbacks.onExit = [this, alive = std::weak_ptr(m_alive), wallpaper](process::RunResult result) {
      DeferredCall::callLater([this, alive, wallpaper, result = std::move(result)] {
        if (alive.expired() || wallpaper != m_previewedWallpaper) {
          return;
        }
        if (!result) {
          kLog.warn("cannot preview the color schemes of '{}': {}", wallpaper, result.err);
          return;
        }
        m_schemePreviews = parseCommunityCatalog(result.out);
        if (m_palettesLoaded) {
          m_palettesLoaded();
        }
      });
    };
    if (!process::runAsync(args, std::move(callbacks), {.timeout = std::chrono::seconds(10)})) {
      kLog.warn("cannot start pollen-theme to preview the color schemes");
    }
    return m_schemePreviews;
  }

  void ThemeService::registerIpc(IpcService& ipc) {
    ipc.bind(pollen::desktop::cli::msg::themeModeToggle, [this](const IpcService::Args&) -> IpcService::Result {
      toggleLightDark();
      return {};
    });
    ipc.bind(pollen::desktop::cli::msg::themeModeGet, [this](const IpcService::Args&) -> IpcService::Result {
      return resolvedMode();
    });
    ipc.bind(pollen::desktop::cli::msg::themeModeSet, [this](const IpcService::Args& args) -> IpcService::Result {
      m_config.setThemeMode(*enumFromKey(kThemeModes, args.positionals.front()));
      return {};
    });
    ipc.bind(pollen::desktop::cli::msg::colorSchemeGet, [this](const IpcService::Args&) -> IpcService::Result {
      const auto& theme = m_config.config().theme;
      return nlohmann::json{{"source", enumToKey(kPaletteSources, theme.source)}, {"name", colorSchemeValue(theme)}};
    });
    ipc.bindRequest(pollen::desktop::ipc::cmd::themePalette, [this](const nlohmann::json&) -> IpcService::Result {
      return nlohmann::json{
          {pollen::desktop::ipc::kPaletteLight, m_isShellLightMode},
          {pollen::desktop::ipc::kPaletteColors, resolvedColors()}
      };
    });
    ipc.bindRequest(pollen::desktop::ipc::cmd::customPalettes, [](const nlohmann::json&) -> IpcService::Result {
      return ipc::community::Catalog{.state = ipc::community::State::Ready, .palettes = availableCustomPalettes()};
    });
    ipc.bindRequest(pollen::desktop::ipc::cmd::communityPalettes, [this](const nlohmann::json&) -> IpcService::Result {
      return communityCatalog();
    });
    ipc.bind(pollen::desktop::cli::msg::colorSchemeSet, [this](const IpcService::Args& args) -> IpcService::Result {
      const auto source = *enumFromKey(kPaletteSources, args.positionals.front());
      if (!m_config.setThemeColorScheme(source, args.positionals[1])) {
        return std::unexpected("unknown scheme/palette or settings not writable");
      }
      return {};
    });
  }

} // namespace pollen::desktop::theme
