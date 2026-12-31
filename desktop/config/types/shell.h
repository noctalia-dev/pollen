#pragma once

#include "config/config_limits.h"
#include "config/types/enum_option.h"
#include "config/types/recording.h"
#include "core/input/key_chord.h"
#include "icons/app_icon.h"
#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/launcher.h"
#include "pollen-desktop-ipc/screenshot.h"
#include "ui/style.h"

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

// One custom launcher list. The provider runs `items`, splits its stdout into
// newline-separated items, and on pick either runs `onPick` (with {item}/{query}
// substituted) or copies the item to the clipboard.
struct LauncherListConfig {
  // The [shell.launcher.lists.<id>] table key. Used as the provider id suffix (list.<id>)
  // and the usage-tracking key.
  std::string id;
  // Shell string run via /bin/sh -lc; stdout lines become items. A tab in a line
  // splits it into title \t detail (the raw line is still the {item} value).
  std::string items;
  // When set, the picked item is substituted into {item} and run detached.
  // When unset, the item is copied to the clipboard.
  std::optional<std::string> onPick;
  // Trigger word (e.g. "ssh"), combined with shell.launcher.provider_prefix like the
  // built-in providers (-> "/ssh"). Without it the list is reachable only through
  // showInSearch = true, otherwise it is unreachable (surfaced as a config warning).
  std::optional<std::string> trigger;
  std::optional<std::string> name;  // Provider overview title; defaults to the id.
  std::optional<std::string> glyph; // Tabler glyph name; defaults to "terminal".
  bool showInSearch = false;        // Include results in non-prefixed search.
  bool allowTyped = false;          // Let typed text become a pickable item.

  bool operator==(const LauncherListConfig&) const = default;
};

struct LauncherProviderConfig {
  std::string name;
  std::string prefix;
  std::optional<bool> global;

  bool operator==(const LauncherProviderConfig&) const = default;
};

using pollen::desktop::ipc::ScreenshotRegionModifier;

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
    float backgroundOpacity = 1.0F; // floating panels and the lock screen panel
    bool borders = true;            // outline on floating panel surfaces
    ColorSpec borderColor = colorSpecFromRole(ColorRole::OutlineVariant);
    float borderWidth = Style::borderWidth;
    bool shadow = true;
    bool listItemBackground = false; // filled rounded background behind launcher/clipboard list items
    PanelPlacement launcherPlacement = PanelPlacement::Floating;
    PanelPlacement clipboardPlacement = PanelPlacement::Floating;
    PanelPlacement controlCenterPlacement = PanelPlacement::Attached;
    PanelPlacement wallpaperPlacement = PanelPlacement::Attached;
    PanelPlacement sessionPlacement = PanelPlacement::Attached;
    PanelPlacement workspaceLayoutPlacement = PanelPlacement::Attached;
    // Screen position per panel (one of kPanelPositions). An attached panel touches the bar,
    // screen frame or display edge there; a floating one keeps a gap. "auto" follows the bar,
    // and so does "center" for an attached panel.
    std::string launcherPosition = "center";
    std::string clipboardPosition = "center";
    std::string controlCenterPosition = "auto";
    std::string wallpaperPosition = "auto";
    std::string sessionPosition = "auto";
    std::string workspaceLayoutPosition = "auto";
    std::int32_t floatingOffset = 8; // logical px gap between a floating/detached panel and the bar edge
    bool openNearClickControlCenter = false;
    bool openNearClickLauncher = false;
    bool openNearClickClipboard = false;
    bool openNearClickWallpaper = false;
    bool openNearClickSession = false;
    bool openNearClickWorkspaceLayout = false;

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

  using LauncherLayout = pollen::desktop::ipc::LauncherLayout;
  using LauncherDefaultView = pollen::desktop::ipc::LauncherDefaultView;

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
    bool sortByUsage = true;
    bool ignoreMouse = false;
    // Desktop entry IDs shown in manual order in the Pinned view.
    std::vector<std::string> pinned;
    /// When true, refresh currency exchange rates from libqalculate's online sources.
    bool fetchExchangeRates = true;
    std::string providerPrefix = "/";
    /// Paste shortcut after a copy-style launcher activation (calculator, emoji, …).
    ClipboardAutoPasteMode autoPaste = ClipboardAutoPasteMode::Auto;

    std::vector<LauncherListConfig> lists;

    struct PanelsConfig {
      // Panel ids the panel provider never lists. Setting this in config.toml
      // replaces the default outright, same as every other list config here.
      std::vector<std::string> ignored{"polkit", "launcher"};

      bool operator==(const PanelsConfig&) const = default;
    } panels;

    std::vector<LauncherProviderConfig> providers;

    bool operator==(const LauncherConfig&) const = default;
  };

  struct KeyboardLayoutConfig {
    std::unordered_map<std::string, std::string> customLabels;

    bool operator==(const KeyboardLayoutConfig&) const = default;
  };

  struct MaterialConfig {
    float backgroundOpacity = 1.0F;
    bool compositorBlur = true;
    bool shadow = true;
    ColorSpec outline = colorSpecFromRole(ColorRole::OutlineVariant);
    float outlineWidth = 0.0F;

    bool operator==(const MaterialConfig&) const = default;
  };

  struct ScreenFrameMonitorOverride {
    std::string match;
    std::optional<std::int32_t> thickness;

    bool operator==(const ScreenFrameMonitorOverride&) const = default;
  };

  struct ScreenFrameConfig {
    std::int32_t thickness = 0;
    std::int32_t radius = static_cast<std::int32_t>(Style::radiusXl);
    std::vector<ScreenFrameMonitorOverride> monitorOverrides;

    bool operator==(const ScreenFrameConfig&) const = default;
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
    ScreenshotRegionModifier regionModifier = ScreenshotRegionModifier::None;
    float regionBorderWidth = 2.0F;
    float regionDimOpacity = 0.65F;
    bool showRegionHint = true;
    bool showRegionDimensions = true;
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

    bool operator==(const ScreenshotConfig&) const = default;
  };

  struct PrivacyConfig {
    std::string micFilterRegex;
    std::string camFilterRegex;
    std::string screenFilterRegex;

    bool operator==(const PrivacyConfig&) const = default;
  };

  struct FontConfig {
    FontConfig() = default; // as an aggregate, GCC 16 reports `family` as maybe-uninitialized in release builds
    std::string family;     // Empty families follow the account preferences.
    std::string monospace;
    float size = pollen::desktop::ipc::fonts::defaultSize; // Points for both families.

    bool operator==(const FontConfig&) const = default;
  };

  float cornerRadiusScale = 1.0F;
  bool windowControls = true;
  bool buttonBorders = true;
  bool inputBorders = true;
  bool popupBorders = true;
  bool popupShadows = true;
  bool cardBorders = true;
  FontConfig font;
  std::string iconTheme; // Empty follows the account icon theme.
  std::string lang;      // empty = auto-detect from $LC_ALL/$LC_MESSAGES/$LANG
  std::string timeFormat = "%H:%M";
  std::string dateFormat = "%A, %x";
  bool offlineMode = false;
  /// Bar name panels attach to when opened without a source bar (IPC, shortcuts).
  /// Empty keeps per-source resolution (widget click bar, else the bar with the panel's widget, else the first bar).
  std::string panelAnchorBar;
  /// Resolve and show the connection's external (WAN) IP in the Control Center network tab.
  bool externalIpEnabled = false;
  bool umbrielOverviewTypeToLaunchEnabled = true;
  bool umbrielAudioProviderEnabled = false;
  PasswordMaskStyle passwordMaskStyle = PasswordMaskStyle::CircleFilled;
  /// Readline-style editing shortcuts in every text input (Ctrl+A moves to the start instead of selecting all).
  bool readlineShortcuts = false;
  /// Read by the Settings app: show every section in full instead of behind "Show more".
  bool settingsAlwaysExpanded = false;
  AnimationConfig animation;
  std::string avatarPath;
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
  int clipboardHistoryMaxEntries = static_cast<int>(pollen::desktop::config::kClipboardHistoryDefaultEntries);
  /// When true, clearing clipboard history or deleting unpinned entries from the panel asks for confirmation first.
  bool clipboardConfirmClearHistory = true;
  bool sharedGlContext = true;
  bool disableMipmaps = false;
  ClipboardAutoPasteMode clipboardAutoPaste = ClipboardAutoPasteMode::Auto;
  std::string clipboardImageActionCommand;
  PanelConfig panel;
  LauncherConfig launcher;
  KeyboardLayoutConfig keyboardLayout;
  MaterialConfig material;
  ScreenFrameConfig screenFrame;
  ScreenCornersConfig screenCorners;
  MprisConfig mpris;
  ScreenshotConfig screenshot;
  pollen::desktop::RecordingConfig recording;
  PrivacyConfig privacy;
  ShellSessionConfig session;

  bool operator==(const ShellConfig&) const = default;
};
