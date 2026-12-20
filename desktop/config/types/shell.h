#pragma once

#include "config/config_limits.h"
#include "config/types/enum_option.h"
#include "core/input/key_chord.h"
#include "ui/style.h"
#include "ui/surface_shadow.h"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// One config-driven dmenu-style launcher entry. The provider runs `command`, splits
// its stdout into newline-separated candidates, and on activation either runs `exec`
// (with {selection}/{query} substituted) or copies the selection to the clipboard.
struct DmenuEntryConfig {
  // Canonical flat identifier; the [shell.launcher.dmenu.entry.<id>] table key. Used as
  // the provider id suffix (dmenu.<id>) and the usage-tracking key.
  std::string id;
  // Shell string run via /bin/sh -lc; stdout lines become candidates. A tab in a line
  // splits it into title \t description (the raw line is still the selection value).
  std::string command;
  // When set, the activated line is substituted into {selection} and run detached.
  // When unset, the selection is copied to the clipboard.
  std::optional<std::string> exec;
  // Launcher trigger word (e.g. "ssh"), combined with shell.launcher.provider_prefix like
  // the built-in providers (-> "/ssh"). Empty leaves the entry reachable only via
  // global = true, otherwise it is unreachable (surfaced as a config warning).
  std::optional<std::string> prefix;
  std::optional<std::string> label; // Provider overview title; defaults to the id.
  std::optional<std::string> glyph; // Tabler glyph name; defaults to "terminal".
  bool global = false;              // Include results in non-prefixed search.
  bool freeform = false;            // Let typed query text become an activatable result.

  bool operator==(const DmenuEntryConfig&) const = default;
};

struct LauncherProviderConfig {
  std::string name;
  std::string prefix;
  std::optional<bool> global;

  bool operator==(const LauncherProviderConfig&) const = default;
};

// Modifier, or the Space key, that must be held to move/resize an already selected capture region.
enum class ScreenshotRegionModifier : std::uint8_t {
  None = 0,
  Super = 1,
  Ctrl = 2,
  Alt = 3,
  Shift = 4,
  Space = 5,
};

constexpr EnumOption<ScreenshotRegionModifier> kScreenshotRegionModifiers[] = {
    {ScreenshotRegionModifier::None, "none", "settings.options.screenshot.region-modifier.none"},
    {ScreenshotRegionModifier::Super, "super", "settings.options.screenshot.region-modifier.super"},
    {ScreenshotRegionModifier::Ctrl, "ctrl", "settings.options.screenshot.region-modifier.ctrl"},
    {ScreenshotRegionModifier::Alt, "alt", "settings.options.screenshot.region-modifier.alt"},
    {ScreenshotRegionModifier::Shift, "shift", "settings.options.screenshot.region-modifier.shift"},
    {ScreenshotRegionModifier::Space, "space", "settings.options.screenshot.region-modifier.space"},
};

// File format for saved screenshots; clipboard copies and pipe commands always receive PNG.
enum class ScreenshotFormat : std::uint8_t {
  Png = 0,
  Jpeg = 1,
  Webp = 2,
  Jxl = 3,
};

constexpr EnumOption<ScreenshotFormat> kScreenshotFormats[] = {
    {ScreenshotFormat::Png, "png", "settings.options.screenshot.format.png"},
    {ScreenshotFormat::Jpeg, "jpeg", "settings.options.screenshot.format.jpeg"},
    {ScreenshotFormat::Webp, "webp", "settings.options.screenshot.format.webp"},
    {ScreenshotFormat::Jxl, "jxl", "settings.options.screenshot.format.jxl"},
};

enum class AppIconSource : std::uint8_t {
  WINDOW,
  DESKTOP,
};

constexpr EnumOption<AppIconSource> kAppIconSources[] = {
    {AppIconSource::WINDOW, "window", "settings.options.shell.app-icon-source.window"},
    {AppIconSource::DESKTOP, "desktop", "settings.options.shell.app-icon-source.desktop"},
};

struct ShellConfig {
  struct AnimationConfig {
    bool enabled = true;
    float speed = 1.0F;

    bool operator==(const AnimationConfig&) const = default;
  };

  struct PanelConfig {
    PanelTransparencyMode transparencyMode = PanelTransparencyMode::Solid;
    bool borders = true; // outline on floating panel surfaces
    ColorSpec borderColor = colorSpecFromRole(ColorRole::OutlineVariant);
    float borderWidth = Style::borderWidth;
    bool shadow = true;                    // cast the global [shell.shadow] from panel surfaces
    bool listItemBackground = false;       // filled rounded background behind launcher/clipboard list items
    bool wallpaperShowNames = true;        // caption wallpaper picker thumbnails with their file name
    std::string floatingLayer = "overlay"; // top | overlay; attached panels follow their bar
    PanelPlacement launcherPlacement = PanelPlacement::Floating;
    PanelPlacement clipboardPlacement = PanelPlacement::Floating;
    PanelPlacement controlCenterPlacement = PanelPlacement::Attached;
    PanelPlacement wallpaperPlacement = PanelPlacement::Attached;
    PanelPlacement sessionPlacement = PanelPlacement::Attached;
    // Screen position per panel (one of kPanelPositions). Pins a floating panel to that
    // screen position. An attached panel follows it only when the position lies on its
    // bar's edge (e.g. bottom_right on a bottom bar aligns to the bar's right end); any
    // other value keeps it bar-centered. Launcher/clipboard default to "center" (the
    // historical center-screen behavior for their floating default).
    std::string launcherPosition = "center";
    std::string clipboardPosition = "center";
    std::string controlCenterPosition = "auto";
    std::string wallpaperPosition = "auto";
    std::string sessionPosition = "auto";
    std::int32_t floatingOffset = 8; // logical px gap between a floating/detached panel and the bar edge
    bool openNearClickControlCenter = false;
    bool openNearClickLauncher = false;
    bool openNearClickClipboard = false;
    bool openNearClickWallpaper = false;
    bool openNearClickSession = false;

    bool operator==(const PanelConfig&) const = default;
  };

  // Launcher behavior/appearance. Panel placement for the launcher surface stays
  // under [shell.panel] (launcher_placement/position/open_near_click_launcher),
  // parallel to every other surface.
  enum class LauncherSearchPosition : std::uint8_t {
    Top = 0,
    Bottom = 1,
  };

  static constexpr EnumOption<LauncherSearchPosition> kLauncherSearchPositions[] = {
      {LauncherSearchPosition::Top, "top", "settings.options.shell.launcher-search-position.top"},
      {LauncherSearchPosition::Bottom, "bottom", "settings.options.shell.launcher-search-position.bottom"},
  };

  enum class LauncherLayout : std::uint8_t {
    Full = 0,
    Simple = 1,
    StartMenu = 2,
  };

  static constexpr EnumOption<LauncherLayout> kLauncherLayouts[] = {
      {LauncherLayout::Full, "full", "settings.options.shell.launcher-layout.full"},
      {LauncherLayout::Simple, "simple", "settings.options.shell.launcher-layout.simple"},
      {LauncherLayout::StartMenu, "startmenu", "settings.options.shell.launcher-layout.startmenu"},
  };

  enum class LauncherDefaultView : std::uint8_t {
    Recent = 0,
    Pinned = 1,
    All = 2,
    Categories = 3,
  };

  static constexpr EnumOption<LauncherDefaultView> kLauncherDefaultViews[] = {
      {LauncherDefaultView::Recent, "recent", "settings.options.shell.launcher-default-view.recent"},
      {LauncherDefaultView::Pinned, "pinned", "settings.options.shell.launcher-default-view.pinned"},
      {LauncherDefaultView::All, "all", "settings.options.shell.launcher-default-view.all"},
      {LauncherDefaultView::Categories, "categories", "settings.options.shell.launcher-default-view.categories"},
  };

  struct LauncherConfig {
    static constexpr std::int32_t kDefaultWidth = 760;

    LauncherLayout layout = LauncherLayout::Full;
    std::int32_t width = kDefaultWidth;
    LauncherSearchPosition searchPosition = LauncherSearchPosition::Bottom;
    LauncherDefaultView defaultView = LauncherDefaultView::Recent;
    // Simple layout only: show the category chip row under the search field.
    bool categories = true;
    bool categoryIconsOnly = false;
    bool showNavigationLabels = true;
    bool showSettingsButton = true;
    bool showSessionButton = true;
    bool showIcons = true;
    bool colorizeIcons = false;
    bool showAppOriginIndicator = true;
    bool compact = false;
    bool appGrid = false;
    bool showAppActions = false;
    bool trackUsage = true;
    bool sortByUsage = true;
    bool ignoreMouse = false;
    // Desktop entry IDs shown in manual order in the Pinned view.
    std::vector<std::string> pinned;
    /// When true, refresh currency exchange rates from libqalculate's online sources.
    bool fetchExchangeRates = true;
    std::string providerPrefix = "/";
    /// Paste shortcut after a copy-style launcher activation (calculator, emoji, …).
    ClipboardAutoPasteMode autoPaste = ClipboardAutoPasteMode::Auto;

    struct DmenuConfig {
      std::vector<DmenuEntryConfig> entries;

      bool operator==(const DmenuConfig&) const = default;
    } dmenu;

    struct PanelsConfig {
      // Panel ids the panel provider never lists. Setting this in config.toml
      // replaces the default outright, same as every other list config here.
      std::vector<std::string> ignored{"polkit", "setup-wizard", "test", "launcher"};

      bool operator==(const PanelsConfig&) const = default;
    } panels;

    std::vector<LauncherProviderConfig> providers;

    bool operator==(const LauncherConfig&) const = default;
  };

  struct KeyboardLayoutConfig {
    std::unordered_map<std::string, std::string> customLabels;

    bool operator==(const KeyboardLayoutConfig&) const = default;
  };

  struct ScreenCornersConfig {
    bool enabled = false;
    std::int32_t size = 32;

    bool operator==(const ScreenCornersConfig&) const = default;
  };

  struct MprisConfig {
    std::vector<std::string> blacklist;

    bool operator==(const MprisConfig&) const = default;
  };

  struct ScreenshotConfig {
    bool saveToFile = true;
    bool copyToClipboard = true;
    bool deleteClearsClipboard = true;
    bool freezeScreen = true;
    bool confirmRegion = false;
    bool rememberLastRegion = false;
    bool showCursor = false;
    bool annotate = false;
    bool skipAnnotateOnCopySave = false;
    bool pipeToCommand = false;
    std::string pipeCommand;
    std::string directory;       // empty = XDG Pictures directory
    std::string filenamePattern; // empty = screenshot_%Y%m%d_%H%M%S
    bool appendModeSuffix = true;
    ScreenshotFormat format = ScreenshotFormat::Png;
    std::int32_t quality = 90; // 1..100; ignored for PNG, 100 = lossless WebP/JPEG XL
    ScreenshotRegionModifier regionModifier = ScreenshotRegionModifier::None;
    float regionBorderWidth = 2.0F;
    float regionDimOpacity = 0.65F;
    bool showRegionHint = true;
    bool showRegionDimensions = true;

    bool operator==(const ScreenshotConfig&) const = default;
  };

  struct PrivacyConfig {
    std::string micFilterRegex;
    std::string camFilterRegex;
    std::string screenFilterRegex;

    bool operator==(const PrivacyConfig&) const = default;
  };

  enum class WindowSwitcherStyle : std::uint8_t {
    Carousel = 0,
    Compact = 1,
    Icons = 2,
    Grid = 3,
  };

  static constexpr EnumOption<WindowSwitcherStyle> kWindowSwitcherStyles[] = {
      {WindowSwitcherStyle::Carousel, "carousel", "settings.options.shell.window-switcher-style.carousel"},
      {WindowSwitcherStyle::Compact, "compact", "settings.options.shell.window-switcher-style.compact"},
      {WindowSwitcherStyle::Icons, "icons", "settings.options.shell.window-switcher-style.icons"},
      {WindowSwitcherStyle::Grid, "grid", "settings.options.shell.window-switcher-style.grid"},
  };

  struct WindowSwitcherConfig {
    WindowSwitcherStyle style = WindowSwitcherStyle::Carousel;
    bool mru = false;
    bool showCaption = true;
    bool showCount = true;
    bool showAppIcon = true;
    bool colorizeIcons = false;
    bool showAllOutputs = true;
    bool currentWorkspaceOnly = false;

    bool operator==(const WindowSwitcherConfig&) const = default;
  };

  float cornerRadiusScale = 1.0F;
  bool buttonBorders = true;
  bool inputBorders = true;
  bool popupBorders = true;
  bool popupShadows = true;
  bool cardBorders = true;
  bool showCloseButtons = true;
  std::string fontFamily;     // empty = fontconfig sans-serif
  std::int32_t fontSize = 14; // logical px of body text; Style::fontSizeBody is the 1.0 text scale
  std::string iconTheme;      // empty = hicolor only
  std::string lang;           // empty = auto-detect from $LC_ALL/$LC_MESSAGES/$LANG
  std::string timeFormat = "{:%H:%M}";
  std::string dateFormat = "%A, %x";
  bool offlineMode = false;
  /// Bar name panels attach to when opened without a source bar (IPC, shortcuts, dock).
  /// Empty keeps per-source resolution (widget click bar, else first enabled bar).
  std::string panelAnchorBar;
  /// Resolve and show the connection's external (WAN) IP in the Control Center network tab.
  bool externalIpEnabled = false;
  bool telemetryEnabled = false;
  bool umbrielOverviewTypeToLaunchEnabled = false;
  bool umbrielAudioProviderEnabled = false;
  bool umbrielOverviewCloseOnLaunchEnabled = false;
  PasswordMaskStyle passwordMaskStyle = PasswordMaskStyle::CircleFilled;
  /// Readline-style editing shortcuts in every text input (Ctrl+A moves to the start instead of selecting all).
  bool readlineShortcuts = false;
  AnimationConfig animation;
  std::string avatarPath;
  bool circularAvatar = true;
  bool settingsExpandAllGroups = false;
  bool showLocation = true;
  AppIconSource appIconSource = AppIconSource::DESKTOP;
  std::optional<ColorSpec> appIconColor;
  bool launchAppsAsSystemdServices = false;
  std::string launchAppsCustomCommand;
  /// When false, disables Wayland clipboard integration (history panel, data-control binding, Input paste/copy hooks).
  bool clipboardEnabled = true;
  /// When true, the shell takes over the selection once the application that copied it exits, so the last copied item
  /// stays pasteable. Independent of history retention: this keeps the live clipboard, not the stored history.
  bool clipboardKeepFromClosedApps = true;
  /// Maximum unpinned clipboard history entries retained (pinned entries are exempt).
  int clipboardHistoryMaxEntries = static_cast<int>(noctalia::config::kClipboardHistoryDefaultEntries);
  /// When true, clearing clipboard history or deleting unpinned entries from the panel asks for confirmation first.
  bool clipboardConfirmClearHistory = true;
  /// Disables per-app tracking and Control Center usage UI.
  bool screenTimeEnabled = false;
  bool screenTimeColorizeIcons = false;
  bool sharedGlContext = true;
  bool disableMipmaps = false;
  ClipboardAutoPasteMode clipboardAutoPaste = ClipboardAutoPasteMode::Auto;
  std::string clipboardImageActionCommand;
  ShadowStyle shadow;
  PanelConfig panel;
  LauncherConfig launcher;
  WindowSwitcherConfig windowSwitcher;
  KeyboardLayoutConfig keyboardLayout;
  ScreenCornersConfig screenCorners;
  MprisConfig mpris;
  ScreenshotConfig screenshot;
  PrivacyConfig privacy;
  ShellSessionConfig session;

  bool operator==(const ShellConfig&) const = default;
};
