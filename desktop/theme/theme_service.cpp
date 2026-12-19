#include "theme/theme_service.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "core/scoped_timer.h"
#include "ipc/ipc_service.h"
#include "net/http_client.h"
#include "shell/app_icon_colorization_settings.h"
#include "system/day_night_schedule.h"
#include "system/process.h"
#include "theme/builtin_palettes.h"
#include "theme/custom_palettes.h"
#include "theme/fixed_palette.h"
#include "theme/fixed_palette_json.h"
#include "theme/palette_transform.h"
#include "theme/scheme.h"
#include "util/string_utils.h"

#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace noctalia::theme {

  namespace {

    constexpr auto kLog = Logger("theme");

    constexpr float kTransitionDurationMs = 400.0F;
    constexpr std::chrono::milliseconds kTransitionTick{8};

    struct ResolvedTheme {
      GeneratedPalette generated;
      Palette palette;
      // Resolved [theme].mode (apps) and the mode Noctalia itself runs in.
      std::string mode;
      std::string shellMode;
    };

    std::string resolvePollenThemeExe() {
      std::error_code ec;
      const auto self = std::filesystem::read_symlink("/proc/self/exe", ec);
      if (!ec) {
        const auto sibling = self.parent_path() / "pollen-theme";
        if (std::filesystem::exists(sibling, ec)) {
          return sibling.string();
        }
      }
      return "pollen-theme";
    }

    std::optional<uint32_t> parseHexArgb(std::string_view hex) {
      if (hex.size() != 7 || hex.front() != '#') {
        return std::nullopt;
      }
      uint32_t rgb = 0;
      const auto [ptr, ec] = std::from_chars(hex.data() + 1, hex.data() + hex.size(), rgb, 16);
      if (ec != std::errc{} || ptr != hex.data() + hex.size()) {
        return std::nullopt;
      }
      return 0xff000000U | rgb;
    }

    bool parseTokenMap(const nlohmann::json& obj, std::unordered_map<std::string, uint32_t>& out) {
      if (!obj.is_object()) {
        return false;
      }
      for (const auto& [key, val] : obj.items()) {
        if (val.is_null()) {
          continue;
        }
        if (!val.is_string()) {
          return false;
        }
        const auto parsed = parseHexArgb(val.get_ref<const std::string&>());
        if (!parsed) {
          return false;
        }
        out.insert_or_assign(key, *parsed);
      }
      return !out.empty();
    }

    // Pure and thread-safe: runs on the wallpaper palette worker via pollen-theme.
    // Requests raw colors only (no transform flags) so callers never apply transforms twice.
    std::optional<GeneratedPalette> decodeWallpaperPalette(const std::string& path, Scheme scheme) {
      constexpr std::size_t kMaxOutputBytes = 256 * 1024;
      const std::vector<std::string> args{
          resolvePollenThemeExe(), path, "--scheme", std::string(schemeToString(scheme)), "--both",
      };
      const auto res = process::runSyncWithTimeoutAndOutputLimit(args, std::chrono::seconds(10), kMaxOutputBytes);
      if (!res || res.outTruncated) {
        kLog.warn(
            "pollen-theme failed for '{}' (exit={}, truncated={}): {}", path, res.exitCode, res.outTruncated, res.err
        );
        return std::nullopt;
      }
      const auto doc = nlohmann::json::parse(res.out, nullptr, false);
      if (doc.is_discarded() || !doc.is_object() || !doc.contains("dark") || !doc.contains("light")) {
        kLog.warn("pollen-theme returned invalid JSON for '{}'", path);
        return std::nullopt;
      }
      GeneratedPalette generated;
      if (!parseTokenMap(doc["dark"], generated.dark) || !parseTokenMap(doc["light"], generated.light)) {
        kLog.warn("pollen-theme returned incomplete token map for '{}'", path);
        return std::nullopt;
      }
      return generated;
    }

    ResolvedTheme resolveBuiltin(const ThemeConfig& cfg, std::string_view mode, std::string_view shellMode) {
      const auto* palette = findBuiltinPalette(cfg.builtinPalette);
      if (palette == nullptr) {
        kLog.warn("unknown builtin palette '{}', falling back to Pollen", cfg.builtinPalette);
        palette = findBuiltinPalette("Pollen");
      }
      const GeneratedPalette generated = expandBuiltinPalette(*palette);
      return {
          .generated = generated,
          .palette = mapGeneratedPaletteMode(shellMode == "light" ? generated.light : generated.dark),
          .mode = std::string(mode),
          .shellMode = std::string(shellMode),
      };
    }

    ResolvedTheme
    makeResolvedFromParsed(const ParsedPaletteFile& parsed, std::string_view mode, std::string_view shellMode) {
      BuiltinPalette bp{
          .name = "community",
          .dark = parsed.dark,
          .light = parsed.light,
      };
      const GeneratedPalette generated = expandBuiltinPalette(bp);
      return {
          .generated = generated,
          .palette = mapGeneratedPaletteMode(shellMode == "light" ? generated.light : generated.dark),
          .mode = std::string(mode),
          .shellMode = std::string(shellMode),
      };
    }

    std::string colorSchemeValue(const ThemeConfig& theme) {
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

    std::string formatColorSchemeLine(const ThemeConfig& theme) {
      std::string out(enumToKey(kPaletteSources, theme.source));
      out.push_back(' ');
      out += colorSchemeValue(theme);
      out.push_back('\n');
      return out;
    }

    bool parseColorSchemeSetArgs(
        std::string_view args, PaletteSource& sourceOut, std::string& valueOut, std::string& errorOut
    ) {
      const auto tokens = StringUtils::splitWhitespace(args);
      if (tokens.size() < 2) {
        errorOut = "error: expected <builtin|wallpaper|community|custom> <name-or-scheme>\n";
        return false;
      }

      const auto source = enumFromKey(kPaletteSources, tokens.front());
      if (!source.has_value()) {
        errorOut = "error: unknown palette source (expected builtin, wallpaper, community, or custom)\n";
        return false;
      }

      std::string value;
      for (std::size_t i = 1; i < tokens.size(); ++i) {
        if (i > 1) {
          value.push_back(' ');
        }
        value += tokens[i];
      }
      value = StringUtils::trim(value);
      if (value.empty()) {
        errorOut = "error: palette or scheme name required\n";
        return false;
      }

      sourceOut = *source;
      valueOut = std::move(value);
      return true;
    }

  } // namespace

  ThemeService::ThemeService(ConfigService& config, HttpClient& httpClient)
      : m_config(config), m_httpClient(httpClient) {
    // Shown until the configured theme resolves.
    setPalette(mapGeneratedPaletteMode(expandBuiltinPalette(*findBuiltinPalette("Pollen")).dark));
  }

  ThemeService::~ThemeService() {
    m_alive.reset();
    {
      std::scoped_lock lock(m_wallpaperWorkerMutex);
      m_wallpaperWorkerShutdown = true;
      m_wallpaperQueued.reset();
    }
    m_wallpaperWorkerCv.notify_all();
    if (m_wallpaperWorker.joinable()) {
      m_wallpaperWorker.join();
    }
  }

  void ThemeService::apply() { resolveAndSet(/*animate=*/false); }

  void ThemeService::onConfigReload() { resolveAndSet(/*animate=*/true); }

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

  void ThemeService::setActiveMode(ThemeMode mode) {
    const auto* favorite = m_config.wallpaperFavorite(m_config.getPaletteWallpaperPath());
    if (favorite != nullptr && favorite->themeMode.has_value()) {
      WallpaperFavorite preset = *favorite;
      preset.themeMode = mode;
      m_config.setWallpaperFavorite(preset.path, preset);
    } else {
      m_config.setThemeMode(mode);
    }
  }

  void ThemeService::toggleLightDark() { setActiveMode(m_isLightMode ? ThemeMode::Dark : ThemeMode::Light); }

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
    setActiveMode(next);
  }

  ThemeMode ThemeService::configuredMode() const noexcept { return m_config.activeTheme().mode; }

  bool ThemeService::isLightMode() const noexcept { return m_isShellLightMode; }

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

  void ThemeService::startCommunityDownload(const std::string& /*name*/) {}

  std::optional<ThemeService::WallpaperPaletteKey>
  ThemeService::wallpaperPaletteKey(const ThemeConfig& cfg, const std::string& wallpaperPath) const {
    if (wallpaperPath.empty()) {
      kLog.warn("wallpaper theme requested but no wallpaper path set");
      return std::nullopt;
    }
    auto scheme = schemeFromString(cfg.wallpaperScheme);
    if (!scheme.has_value()) {
      kLog.warn("unknown wallpaper scheme '{}', falling back to m3-content", cfg.wallpaperScheme);
      scheme = Scheme::Content;
    }
    std::error_code ec;
    const auto writeTime = std::filesystem::last_write_time(wallpaperPath, ec);
    return WallpaperPaletteKey{
        .path = wallpaperPath,
        .schemeName = cfg.wallpaperScheme,
        .scheme = *scheme,
        .mtimeNs = ec ? 0 : static_cast<std::int64_t>(writeTime.time_since_epoch().count()),
    };
  }

  bool ThemeService::wallpaperCacheMatches(const WallpaperPaletteKey& key) const {
    return key.mtimeNs != 0 && m_wallpaperCacheGenerated.has_value() && m_wallpaperCacheKey == key;
  }

  void ThemeService::storeWallpaperCache(const WallpaperPaletteKey& key, const GeneratedPalette& generated) {
    if (key.mtimeNs == 0) {
      return;
    }
    m_wallpaperCacheGenerated = generated;
    m_wallpaperCacheKey = key;
  }

  std::optional<GeneratedPalette>
  ThemeService::resolveWallpaperGenerated(const ThemeConfig& cfg, const std::string& wallpaperPath) {
    const auto key = wallpaperPaletteKey(cfg, wallpaperPath);
    if (!key) {
      return std::nullopt;
    }
    if (wallpaperCacheMatches(*key)) {
      return m_wallpaperCacheGenerated;
    }
    auto generated = decodeWallpaperPalette(key->path, key->scheme);
    if (generated) {
      storeWallpaperCache(*key, *generated);
    }
    return generated;
  }

  ThemeService::WallpaperLookup
  ThemeService::lookupWallpaperGenerated(const ThemeConfig& cfg, const std::string& wallpaperPath) {
    const auto key = wallpaperPaletteKey(cfg, wallpaperPath);
    if (!key) {
      return {};
    }
    if (wallpaperCacheMatches(*key)) {
      return {.generated = m_wallpaperCacheGenerated};
    }
    // An unstat-able file cannot be cached or decoded safely on the UI thread.
    if (key->mtimeNs == 0) {
      return {};
    }
    if (m_wallpaperFailed == key) {
      return {};
    }
    requestWallpaperPalette(*key);
    return {.pending = true};
  }

  void ThemeService::requestWallpaperPalette(const WallpaperPaletteKey& key) {
    if (m_wallpaperRequested == key) {
      return;
    }
    m_wallpaperRequested = key;
    {
      std::scoped_lock lock(m_wallpaperWorkerMutex);
      m_wallpaperQueued = key;
    }
    if (!m_wallpaperWorker.joinable()) {
      m_wallpaperWorker = std::thread([this] { wallpaperWorkerLoop(); });
    }
    m_wallpaperWorkerCv.notify_one();
  }

  void ThemeService::wallpaperWorkerLoop() {
    const std::weak_ptr<bool> alive = m_alive;
    while (true) {
      WallpaperPaletteKey key;
      {
        std::unique_lock lock(m_wallpaperWorkerMutex);
        m_wallpaperWorkerCv.wait(lock, [this] { return m_wallpaperWorkerShutdown || m_wallpaperQueued.has_value(); });
        if (m_wallpaperWorkerShutdown) {
          return;
        }
        key = std::move(*m_wallpaperQueued);
        m_wallpaperQueued.reset();
      }
      auto generated = decodeWallpaperPalette(key.path, key.scheme);
      DeferredCall::callLater([this, alive, key = std::move(key), generated = std::move(generated)] mutable {
        if (alive.expired()) {
          return;
        }
        onWallpaperPaletteDecoded(key, std::move(generated));
      });
    }
  }

  void
  ThemeService::onWallpaperPaletteDecoded(const WallpaperPaletteKey& key, std::optional<GeneratedPalette> generated) {
    if (m_wallpaperRequested != key) {
      return; // superseded by a newer wallpaper or scheme
    }
    m_wallpaperRequested.reset();
    if (generated) {
      storeWallpaperCache(key, *generated);
    } else {
      m_wallpaperFailed = key;
    }
    if (m_config.activeTheme().source == PaletteSource::Wallpaper) {
      resolveAndSet(/*animate=*/true);
    }
  }

  void ThemeService::resolveAndSet(bool animate) {
    const auto& cfg = m_config.activeTheme();
    // [theme].mode is the app-facing mode; the shell either follows it or runs its own.
    // Both resolve `auto` against one schedule evaluation.
    std::optional<bool> scheduleNight;
    const auto modeName = [&](ThemeMode themeMode) -> std::string {
      if (themeMode != ThemeMode::Auto) {
        return themeMode == ThemeMode::Light ? "light" : "dark";
      }
      if (!scheduleNight.has_value()) {
        scheduleNight = day_night_schedule::evaluate(m_config.config().location, m_autoLatitude, m_autoLongitude).night;
      }
      return *scheduleNight ? "dark" : "light";
    };
    const std::string mode = modeName(cfg.mode);
    const std::string shellMode = modeName(shellThemeMode(cfg));

    std::optional<ResolvedTheme> resolved;
    if (cfg.source == PaletteSource::Custom && !cfg.customPalette.empty()) {
      const auto path = customPalettePath(cfg.customPalette);
      if (std::filesystem::exists(path)) {
        if (auto parsed = parsePaletteFile(path)) {
          resolved = makeResolvedFromParsed(*parsed, mode, shellMode);
        }
      }
      if (!resolved.has_value()) {
        kLog.warn("custom palette '{}' not found or invalid; falling back to builtin", cfg.customPalette);
      }
    } else if (cfg.source == PaletteSource::Wallpaper) {
      const std::string wallpaperPath = m_config.getPaletteWallpaperPath();
      WallpaperLookup lookup = lookupWallpaperGenerated(cfg, wallpaperPath);
      if (lookup.pending) {
        rescheduleAutoTimer();
        return;
      }
      if (lookup.generated) {
        // Applied after the wallpaper cache, which stores the palette-style colors, so toggling
        // terminal_colors never needs a regeneration.
        if (cfg.terminalColors == TerminalColors::Standard) {
          applyStandardTerminalColors(*lookup.generated);
        }
        const GeneratedPalette& generated = *lookup.generated;
        resolved = ResolvedTheme{
            .generated = generated,
            .palette = mapGeneratedPaletteMode(shellMode == "light" ? generated.light : generated.dark),
            .mode = mode,
            .shellMode = shellMode,
        };
      }
    }
    if (!resolved.has_value()) {
      resolved = resolveBuiltin(cfg, mode, shellMode);
    }

    // Every source funnels through here, so the transform covers wallpaper-generated,
    // builtin, community and custom palettes alike. It runs after the wallpaper cache,
    // which keeps storing the untransformed palette, so toggling this cannot serve a stale one.
    if (cfg.pureBlackDark) {
      applyPureBlackDark(resolved->generated);
    }
    if (m_config.config().accessibility.highContrast) {
      applyHighContrast(resolved->generated);
    }

    if (cfg.pureBlackDark || m_config.config().accessibility.highContrast) {
      if (resolved->shellMode != "light") {
        resolved->palette = mapGeneratedPaletteMode(resolved->generated.dark);
      } else {
        resolved->palette = mapGeneratedPaletteMode(resolved->generated.light);
      }
    }

    queueResolvedCallback(resolved->generated, resolved->mode);
    m_isLightMode = resolved->mode == "light";
    m_isShellLightMode = resolved->shellMode == "light";

    if (animate) {
      setResolvedThemeLight(m_isShellLightMode);
      notifyShellAppIconColorizationChanged();
      startTransition(resolved->palette);
    } else {
      if (m_transitionAnimId == 0 && palette == resolved->palette) {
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
      setPalette(resolved->palette);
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
    const auto& theme = m_config.activeTheme();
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

    const std::string wallpaperPath = m_config.getPaletteWallpaperPath();
    auto generated = resolveWallpaperGenerated(cfg, wallpaperPath);
    if (!generated) {
      return fail("failed to generate palette from wallpaper");
    }
    if (cfg.terminalColors == TerminalColors::Standard) {
      applyStandardTerminalColors(*generated);
    }

    const std::string name = allocateCustomPaletteName(wallpaperPath, cfg.wallpaperScheme);
    if (name.empty()) {
      return fail("failed to allocate custom palette name");
    }

    if (!saveCustomPaletteFromGenerated(name, *generated, errorOut)) {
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

  void ThemeService::registerIpc(IpcService& ipc) {
    ipc.bind(noctalia::cli::msg::themeModeToggle, [this](const std::string&) -> std::string {
      toggleLightDark();
      return "ok\n";
    });
    ipc.bind(
        noctalia::cli::msg::themeModeGet,
        [this](const std::string&) -> std::string {
          std::string out(resolvedMode());
          out.push_back('\n');
          return out;
        },
        IpcService::HandlerOptions{.actionEditorVisibility = IpcService::ActionEditorVisibility::Hidden}
    );
    ipc.bind(noctalia::cli::msg::themeModeSet, [this](const std::string& args) -> std::string {
      const std::string token = StringUtils::trim(args);
      const auto mode = enumFromKey(kThemeModes, token);
      if (!mode.has_value()) {
        return "error: expected dark, light, or auto\n";
      }
      m_config.setThemeMode(*mode);
      return "ok\n";
    });
    ipc.bind(
        noctalia::cli::msg::colorSchemeGet,
        [this](const std::string&) -> std::string { return formatColorSchemeLine(m_config.activeTheme()); },
        IpcService::HandlerOptions{.actionEditorVisibility = IpcService::ActionEditorVisibility::Hidden}
    );
    ipc.bind(noctalia::cli::msg::colorSchemeSet, [this](const std::string& args) -> std::string {
      PaletteSource source = PaletteSource::Builtin;
      std::string value;
      std::string error;
      if (!parseColorSchemeSetArgs(args, source, value, error)) {
        return error;
      }
      if (!m_config.setThemeColorScheme(source, value)) {
        return "error: unknown scheme/palette or settings not writable\n";
      }
      return "ok\n";
    });
  }

} // namespace noctalia::theme
