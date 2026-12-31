#pragma once

#include "config/color_spec.h"
#include "config/config_limits.h"
#include "config/types/audio.h"
#include "config/types/bar.h"
#include "config/types/battery.h"
#include "config/types/bluetooth.h"
#include "config/types/brightness.h"
#include "config/types/calendar.h"
#include "config/types/control_center.h"
#include "config/types/desktop_icons.h"
#include "config/types/enum_option.h"
#include "config/types/hooks.h"
#include "config/types/keybinds.h"
#include "config/types/location.h"
#include "config/types/night_light.h"
#include "config/types/plugins.h"
#include "config/types/storage.h"
#include "config/types/system.h"
#include "config/types/theme.h"
#include "config/types/weather.h"
#include "config/widget_setting_value.h"
#include "core/input/key_chord.h"
#include "core/input/keybind_action.h"
#include "pollen-desktop-ipc/lock_appearance.h"
#include "pollen-desktop-ipc/notification_filters.h"
#include "render/text/text_font.h"
#include "system/sysmon_threshold_profile.h"
#include "ui/style.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

struct WaylandOutput;

enum class SessionActionButtonVariant : std::uint8_t {
  Default,
  Primary,
  Secondary,
  Destructive,
  Outline,
  Ghost,
};

struct SessionPanelActionConfig {
  // One of kSessionActions, or "command".
  std::string action;
  bool enabled = true;
  // When set, runs via `process::runAsync` (shell string) instead of the built-in handler.
  std::optional<std::string> command = std::nullopt;
  std::optional<std::string> label = std::nullopt;
  std::optional<std::string> glyph = std::nullopt;
  SessionActionButtonVariant variant = SessionActionButtonVariant::Default;
  std::optional<KeyChord> shortcut = std::nullopt;
  /// When > 0, the action arms a countdown (seconds) before running; activate again to confirm immediately.
  double countdownSeconds = 0.0;

  bool operator==(const SessionPanelActionConfig&) const = default;
};

struct ShellSessionConfig {
  std::vector<SessionPanelActionConfig> actions;
  // Lay the session panel actions out over multiple rows of `gridColumns` instead of
  // fitting them on a single row.
  bool grid = false;
  std::int32_t gridColumns = 3;
  bool showShortcuts = true;
  // Optional overrides for built-in session power commands. Empty = auto-detect at runtime.
  struct ShellSessionPowerConfig {
    // Shell strings run with `/bin/sh -lc` (shell=True).
    // When unset, Pollen Desktop tries a prioritized backend list (systemd/logind/privileged helpers).
    std::optional<std::string> suspend;
    std::optional<std::string> reboot;
    std::optional<std::string> shutdown;

    bool operator==(const ShellSessionPowerConfig&) const = default;
  } power;

  bool operator==(const ShellSessionConfig&) const = default;
};

struct IdleBehaviorConfig {
  std::string name;
  bool enabled = true;
  double timeoutSeconds = 0.0;
  /// lock | screen_off | suspend | lock_and_suspend | command (custom shell strings)
  std::string action;
  std::string command;
  std::string resumeCommand;
  /// When `action` is `suspend`, lock the session before running suspend so lock surfaces are ready (recommended).
  bool lockBeforeSuspend = true;
  /// Shorter timeout (seconds) applied only while the session is locked; 0 = always use timeoutSeconds.
  double lockedTimeoutSeconds = 0.0;

  bool operator==(const IdleBehaviorConfig&) const = default;
};

using NotificationFilterConfig = pollen::desktop::ipc::notifications::Filter;

struct IdleConfig {
  std::vector<IdleBehaviorConfig> behaviors;
  /// When > 0, after the compositor reports idle the shell fades a fullscreen overlay (surface color)
  /// from transparent to opaque over this many seconds, then runs `command`. Compositor activity during
  /// the fade cancels. When 0, the idle command runs immediately with no overlay.
  float preActionFadeSeconds = 2.0F;

  bool operator==(const IdleConfig&) const = default;
};

std::vector<SessionPanelActionConfig> defaultSessionPanelActions();
std::vector<IdleBehaviorConfig> defaultIdleBehaviors();

enum class IdleActionKind : std::uint8_t {
  None = 0,
  Command,
  Lock,
  ScreenOff,
  ScreenOn,
  Suspend,
  LockAndSuspend,
};

struct IdleActionRequest {
  IdleActionKind kind = IdleActionKind::None;
  std::string command;
  bool lockBeforeSuspend = true;

  bool operator==(const IdleActionRequest&) const = default;
};

struct ResolvedIdleBehavior {
  IdleActionRequest idleAction;
  IdleActionRequest resumeAction;
  std::string resumeCommand;

  bool operator==(const ResolvedIdleBehavior&) const = default;
};

void normalizeIdleBehaviorAction(IdleBehaviorConfig& behavior);
ResolvedIdleBehavior resolveIdleBehaviorActions(const IdleBehaviorConfig& behavior);

using ConfigOverrideValue = std::variant<
    bool, std::int64_t, double, std::string, std::vector<std::string>, std::vector<SessionPanelActionConfig>,
    std::vector<IdleBehaviorConfig>, std::vector<NotificationFilterConfig>, std::vector<KeyChord>,
    std::vector<BarGroup>>;

// Optional rounded background behind a bar widget.
// Padding, radius, and border width are configurable.
struct WidgetBackgroundSpec {
  bool enabled = false;
  ColorSpec fill = colorSpecFromRole(ColorRole::SurfaceContainer);
  // Opaque group ID (auto-generated). Adjacent widgets in the same section with the same non-empty ID share one
  // shell and inherit the group's `BarGroup`.
  std::string group;
  // No outline when the resolved border color is empty.
  std::optional<ColorSpec> border;
  // Outline thickness in logical pixels before content-scale (see `background.border_width` / bar default).
  float borderWidth = Style::borderWidth;
  // Icon + primary label color when the background is visible; unset = widget defaults.
  std::optional<ColorSpec> foreground;
  // Inner padding in logical pixels before content-scale (see `background.padding` / bar default).
  float padding = Style::barWidgetBackgroundPadding;
  // Corner radius in logical pixels before content-scale; unset means automatic pill radius.
  std::optional<float> radius;
  // Background opacity multiplier (0.0–1.0).
  float opacity = 1.0F;
  bool hoverHighlight = true;
  // Accordion mode (groups only): collapse to the first member; hover expands.
  bool accordion = false;
  BarAccordionDirection accordionDirection = BarAccordionDirection::End;
  // Accordion unfold animation time in milliseconds; unset means kBarRevealDurationMs.
  std::optional<float> accordionDurationMs;
  // Accordion hover time in milliseconds before unfolding starts; unset means kBarRevealDelayMs, 0 reacts at once.
  std::optional<float> accordionDelayMs;
  // Gap between group members; unset inherits the bar's widget_spacing. Meaningless for single widgets.
  std::optional<float> widgetSpacing;

  bool operator==(const WidgetBackgroundSpec&) const = default;
};

struct CommonWidgetOptions {
  bool enabled = true;
  bool anchor = false;
  bool interactive = true;
  float contentScale = 1.0F;
  float fontScale = 1.0F;
  bool showTooltip = true;
  std::optional<ColorSpec> color;
  std::optional<ColorSpec> iconColor;
  TextFont font; // resolved family, weight and slant; the widget picks sizes
  std::string customLabel;
  bool showGlyph = true;
  WidgetBackgroundSpec background;
  std::string scrollRepeat = "auto";
  bool enableScroll = true;
};

// Groups replace the member's toggle. Keep the style even when disabled for widgets that reuse it internally.
WidgetBackgroundSpec
resolveWidgetBackground(const BarConfig& bar, const WidgetConfig* widget, const BarGroup* group = nullptr);
CommonWidgetOptions resolveCommonWidgetOptions(
    const BarConfig& bar, const WidgetConfig* widget, std::string_view widgetType, float barScale,
    const BarGroup* group = nullptr
);

// Returns the group for `id` on this bar, or nullptr if `id` is empty or unregistered.
const BarGroup* findBarGroup(const BarConfig& bar, const std::string& id);

// Group ids the scope's lanes reference. A monitor override with no group of its own reads
// the bar's array, so its lanes belong to the bar scope's reference set.
std::set<std::string> groupRefsForBarScope(const BarConfig& bar);
std::set<std::string> groupRefsForMonitorScope(const BarConfig& bar, const BarMonitorOverride& monitorOverride);

// Rebuilds an overriding group array against the config-file array, in file order: an
// overridden group keeps its edited style, a file group the lanes reference again comes back, and a
// GUI-created group survives only while a lane still references it (nothing can reach it otherwise).
std::vector<BarGroup> reconcileGroups(
    const std::vector<BarGroup>& current, const std::vector<BarGroup>& base, const std::set<std::string>& referenced
);
float resolveWidgetContentScale(float barScale, const WidgetConfig* widget, std::string_view context = "widget.scale");
float resolveWidgetFontScale(float barFontScale, const WidgetConfig* widget, std::string_view context = "widget");

// Shared output selector matching used by monitor-scoped config and IPC selectors.
// Matches connector name exactly, or a word-boundary token within output description.
bool outputMatchesSelector(const std::string& match, const WaylandOutput& output);

enum class WallpaperFillMode : std::uint8_t {
  Center = 0,
  Crop = 1,
  Fit = 2,
  Stretch = 3,
  Repeat = 4,
  Span = 5,
};

enum class WallpaperTransition : std::uint8_t {
  Fade = 0,
  Wipe = 1,
  Disc = 2,
  Stripes = 3,
  Zoom = 4,
  Honeycomb = 5,
  Vortex = 6,
  Pixel = 7,
  Diamond = 8,
  Golden = 9,
  Melt = 10,
  Crt = 11,
};

struct WallpaperMonitorOverride {
  std::string match;
  std::optional<bool> enabled;
  std::optional<ColorSpec> fillColor;
  std::optional<std::string> directory;
  std::optional<std::string> directoryLight;
  std::optional<std::string> directoryDark;

  bool operator==(const WallpaperMonitorOverride&) const = default;
};

struct WallpaperAutomationConfig {
  enum class Order : std::uint8_t {
    Random = 0,
    Alphabetical = 1,
  };

  bool enabled = false;
  std::int32_t intervalSeconds = 1800;
  Order order = Order::Random;
  bool recursive = false;
  bool pauseOnFullscreen = false;

  bool operator==(const WallpaperAutomationConfig&) const = default;
};

struct WallpaperConfig {
  bool enabled = true;
  WallpaperFillMode fillMode = WallpaperFillMode::Crop;
  std::optional<ColorSpec> fillColor;
  std::vector<WallpaperTransition> transitions = {WallpaperTransition::Fade,    WallpaperTransition::Wipe,
                                                  WallpaperTransition::Disc,    WallpaperTransition::Stripes,
                                                  WallpaperTransition::Zoom,    WallpaperTransition::Honeycomb,
                                                  WallpaperTransition::Vortex,  WallpaperTransition::Pixel,
                                                  WallpaperTransition::Diamond, WallpaperTransition::Golden,
                                                  WallpaperTransition::Melt,    WallpaperTransition::Crt};
  float transitionDurationMs = 1500.0F;
  float edgeSmoothness = 0.3F;
  bool transitionOnStartup = false;
  bool syncTransitions = true; // all monitors share one random effect per change batch
  std::string directory;       // empty = XDG_PICTURES_DIR
  std::string directoryLight;  // empty = directory
  std::string directoryDark;   // empty = directory
  bool perMonitorDirectories = false;
  WallpaperAutomationConfig automation;
  std::vector<WallpaperMonitorOverride> monitorOverrides;

  bool operator==(const WallpaperConfig&) const = default;
};

struct BackdropConfig {
  bool enabled = false;
  float tintIntensity = 0.5F;

  bool operator==(const BackdropConfig&) const = default;
};

// How the lock screen looks belongs to pollen-greeter. The desktop only decides when to request a lock.
struct LockscreenConfig {
  // Lock on PrepareForSleep (lid close / systemctl suspend) via logind sleep-delay inhibit.
  // Distinct from idle/session lock_and_suspend actions.
  bool lockBeforeSuspend = true;

  bool operator==(const LockscreenConfig&) const = default;
};

struct DesktopWidgetsGridState {
  bool visible = true;
  std::int32_t cellSize = 16;
  std::int32_t majorInterval = 4;

  bool operator==(const DesktopWidgetsGridState&) const = default;
};

enum class DesktopWidgetAnchor : std::uint8_t {
  TopLeft,
  TopCenter,
  TopRight,
  CenterLeft,
  Center,
  CenterRight,
  BottomLeft,
  BottomCenter,
  BottomRight,
};

constexpr EnumOption<DesktopWidgetAnchor> kDesktopWidgetAnchors[] = {
    {DesktopWidgetAnchor::TopLeft, "top_left", "settings.options.screen-position.top-left"},
    {DesktopWidgetAnchor::TopCenter, "top_center", "settings.options.screen-position.top-center"},
    {DesktopWidgetAnchor::TopRight, "top_right", "settings.options.screen-position.top-right"},
    {DesktopWidgetAnchor::CenterLeft, "center_left", "settings.options.screen-position.center-left"},
    {DesktopWidgetAnchor::Center, "center", "settings.options.screen-position.center"},
    {DesktopWidgetAnchor::CenterRight, "center_right", "settings.options.screen-position.center-right"},
    {DesktopWidgetAnchor::BottomLeft, "bottom_left", "settings.options.screen-position.bottom-left"},
    {DesktopWidgetAnchor::BottomCenter, "bottom_center", "settings.options.screen-position.bottom-center"},
    {DesktopWidgetAnchor::BottomRight, "bottom_right", "settings.options.screen-position.bottom-right"},
};

struct DesktopWidgetState {
  std::string id;
  std::string type = "clock";
  std::string outputName;
  DesktopWidgetAnchor anchor = DesktopWidgetAnchor::Center;
  // Reference canvas pixels inward from an edge, or right/down from the center.
  float offsetX = 0.0F;
  float offsetY = 0.0F;
  // Box size in reference canvas pixels. 0 means "unsized": the tile
  // auto-fits the content's natural size. Resizing in the editor sets explicit values.
  float boxWidth = 0.0F;
  float boxHeight = 0.0F;
  float rotationRad = 0.0F;
  bool flipX = false;
  bool flipY = false;
  bool enabled = true;
  std::unordered_map<std::string, WidgetSettingValue> settings;

  bool operator==(const DesktopWidgetState&) const = default;
};

struct DesktopWidgetCanvas {
  int width = 0;
  int height = 0;

  bool operator==(const DesktopWidgetCanvas&) const = default;
};

struct DesktopWidgetProfile {
  std::vector<DesktopWidgetState> widgets;
  std::map<std::string, DesktopWidgetCanvas, std::less<>> canvases;

  bool operator==(const DesktopWidgetProfile&) const = default;
};

struct DesktopWidgetsConfig {
  bool enabled = true;
  DesktopWidgetsGridState grid;
  std::string activeProfile = "default";
  std::map<std::string, DesktopWidgetProfile, std::less<>> profiles{{"default", {}}};

  const auto& profile() const { return profiles.at(activeProfile); }
  auto& profile() { return profiles.at(activeProfile); }
  const auto& widgets() const { return profile().widgets; }
  auto& widgets() { return profile().widgets; }

  bool operator==(const DesktopWidgetsConfig&) const = default;
};

struct OsdKindsConfig {
  bool volume = true;
  bool volumeOutput = true;
  bool volumeInput = true;
  bool brightness = true;
  bool wifi = true;
  bool bluetooth = true;
  bool powerProfile = true;
  bool caffeine = true;
  bool nightlight = true;
  bool dnd = true;
  bool lockKeys = true;
  bool keyboardLayout = true;
  bool submap = false;
  bool media = true;
  bool mediaVolume = true;
  bool privacy = true;
  bool keyboardBacklight = true;
  bool custom = true;
  bool operator==(const OsdKindsConfig&) const = default;
};

struct OsdConfig {
  bool enabled = true; // master gate for all OSD popups
  std::string position = "top_center";
  std::string positionVertical = "top_center";
  std::string orientation = "horizontal";
  std::int32_t hideDelayMs = 1400;
  float scale = 1.0F;
  float backgroundOpacity = 0.85F;
  bool border = true; // outline around OSD popup cards
  ColorSpec borderColor = colorSpecFromRole(ColorRole::OutlineVariant);
  float borderWidth = Style::borderWidth;
  bool followFocusedOutput = false;
  int offsetX = 20;
  int offsetY = 8;
  std::vector<std::string> monitors;
  OsdKindsConfig kinds;

  bool operator==(const OsdConfig&) const = default;
};

struct NotificationConfig {
  static constexpr std::int32_t kDefaultWidth = 360;

  bool enableDaemon = true;
  bool showAppName = true;
  bool colorizeIcons = false;
  bool showActions = true;
  bool showProgressBar = true;
  bool groupByApp = true;
  std::string position = "top_right";
  float scale = 1.0F;
  std::int32_t width = kDefaultWidth;
  float backgroundOpacity = 0.85F; // toast card background alpha (0.0–1.0)
  bool border = true;              // outline around toast cards
  ColorSpec borderColor = colorSpecFromRole(ColorRole::OutlineVariant);
  float borderWidth = Style::borderWidth;
  bool followFocusedOutput = false;
  int offsetX = 20; // absolute horizontal margin from the screen edge
  int offsetY = 8;  // absolute vertical margin from the screen edge
  std::vector<std::string> monitors;
  bool collapseOnDismiss = true;
  bool keepDismissedInHistory = true;
  int historyRetentionHours = 0;
  int maxVisible = 0; // 0 = unlimited (space-based only)

  std::vector<NotificationFilterConfig> filters;

  bool operator==(const NotificationConfig&) const = default;
};

constexpr EnumOption<SessionActionButtonVariant> kSessionActionButtonVariants[] = {
    {SessionActionButtonVariant::Default, "default", "settings.session-actions.variant.default"},
    {SessionActionButtonVariant::Primary, "primary", "settings.session-actions.variant.primary"},
    {SessionActionButtonVariant::Secondary, "secondary", "settings.session-actions.variant.secondary"},
    {SessionActionButtonVariant::Destructive, "destructive", "settings.session-actions.variant.destructive"},
    {SessionActionButtonVariant::Outline, "outline", "settings.session-actions.variant.outline"},
    {SessionActionButtonVariant::Ghost, "ghost", "settings.session-actions.variant.ghost"},
};

enum class ClipboardAutoPasteMode : std::uint8_t {
  Off = 0,
  Auto = 1,
  CtrlV = 2,
  CtrlShiftV = 3,
  ShiftInsert = 4,
};

constexpr EnumOption<ClipboardAutoPasteMode> kClipboardAutoPasteModes[] = {
    {ClipboardAutoPasteMode::Off, "off", "common.states.off"},
    {ClipboardAutoPasteMode::Auto, "auto", "common.states.auto"},
    {ClipboardAutoPasteMode::CtrlV, "ctrl_v", "settings.options.clipboard.auto-paste.ctrl-v"},
    {ClipboardAutoPasteMode::CtrlShiftV, "ctrl_shift_v", "settings.options.clipboard.auto-paste.ctrl-shift-v"},
    {ClipboardAutoPasteMode::ShiftInsert, "shift_insert", "settings.options.clipboard.auto-paste.shift-insert"},
};

enum class PasswordMaskStyle : std::uint8_t {
  CircleFilled = 0,
  RandomIcons = 1,
};

constexpr EnumOption<PasswordMaskStyle> kPasswordMaskStyles[] = {
    {PasswordMaskStyle::CircleFilled, pollen::desktop::ipc::appearance::defaultStyle,
     "settings.options.shell.password-style.filled-circles"},
    {PasswordMaskStyle::RandomIcons, pollen::desktop::ipc::appearance::randomStyle,
     "settings.options.shell.password-style.random-icons"},
};

enum class PanelTransparencyMode : std::uint8_t {
  Solid = 0,
  Soft = 1,
  Glass = 2,
};

constexpr EnumOption<PanelTransparencyMode> kPanelTransparencyModes[] = {
    {PanelTransparencyMode::Solid, "solid", "settings.options.shell.panel-transparency.solid"},
    {PanelTransparencyMode::Soft, "soft", "settings.options.shell.panel-transparency.soft"},
    {PanelTransparencyMode::Glass, "glass", "settings.options.shell.panel-transparency.glass"},
};

float panelCardOpacityForTransparencyMode(PanelTransparencyMode mode, float panelBackgroundOpacity) noexcept;
float detachedPanelBackgroundOpacityForTransparencyMode(PanelTransparencyMode mode) noexcept;

enum class PanelPlacement : std::uint8_t {
  Attached = 0,
  Floating = 1,
};

constexpr EnumOption<PanelPlacement> kPanelPlacements[] = {
    {PanelPlacement::Attached, "attached", "settings.options.shell.panel-placement.attached"},
    {PanelPlacement::Floating, "floating", "settings.options.shell.panel-placement.floating"},
};

// Screen-anchor tokens for a floating panel's `<panel>_position`. "auto" keeps the
// panel bar-relative (the historical floating behavior); "center" reserves the
// screen center; the rest anchor to a screen edge/corner. Same vocabulary as the
// OSD/notification `position`.
constexpr std::string_view kPanelPositions[] = {"auto",          "center",      "top_left",     "top_center",
                                                "top_right",     "center_left", "center_right", "bottom_left",
                                                "bottom_center", "bottom_right"};

constexpr std::string_view kOsdPositions[] = {"top_left",     "top_center",  "top_right",     "center_left", "center",
                                              "center_right", "bottom_left", "bottom_center", "bottom_right"};
constexpr std::string_view kNotificationPositions[] = {"top_left",    "top_center",    "top_right",
                                                       "bottom_left", "bottom_center", "bottom_right"};
constexpr std::string_view kWeatherUnits[] = {"metric", "imperial"};
// Session panel actions with a handler of their own. "command" runs the user's.
constexpr std::string_view kSessionActions[] = {"lock",   "logout",      "suspend", "lock_and_suspend",
                                                "reboot", "reboot_uefi", "shutdown"};

constexpr EnumOption<WallpaperFillMode> kWallpaperFillModes[] = {
    {WallpaperFillMode::Center, "center", "settings.options.wallpaper.fill.center"},
    {WallpaperFillMode::Crop, "crop", "settings.options.wallpaper.fill.crop"},
    {WallpaperFillMode::Fit, "fit", "settings.options.wallpaper.fill.fit"},
    {WallpaperFillMode::Stretch, "stretch", "settings.options.wallpaper.fill.stretch"},
    {WallpaperFillMode::Repeat, "repeat", "settings.options.wallpaper.fill.repeat"},
    {WallpaperFillMode::Span, "span", "settings.options.wallpaper.fill.span"},
};

constexpr EnumOption<WallpaperAutomationConfig::Order> kWallpaperAutomationOrders[] = {
    {WallpaperAutomationConfig::Order::Random, "random", "settings.options.wallpaper.order.random"},
    {WallpaperAutomationConfig::Order::Alphabetical, "alphabetical", "settings.options.wallpaper.order.alphabetical"},
};

constexpr EnumOption<WallpaperTransition> kWallpaperTransitions[] = {
    {WallpaperTransition::Crt, "crt", "settings.options.wallpaper.transition.crt"},
    {WallpaperTransition::Diamond, "diamond", "settings.options.wallpaper.transition.diamond"},
    {WallpaperTransition::Disc, "disc", "settings.options.wallpaper.transition.disc"},
    {WallpaperTransition::Fade, "fade", "settings.options.wallpaper.transition.fade"},
    {WallpaperTransition::Golden, "golden", "settings.options.wallpaper.transition.golden"},
    {WallpaperTransition::Honeycomb, "honeycomb", "settings.options.wallpaper.transition.honeycomb"},
    {WallpaperTransition::Melt, "melt", "settings.options.wallpaper.transition.melt"},
    {WallpaperTransition::Pixel, "pixel", "settings.options.wallpaper.transition.pixel"},
    {WallpaperTransition::Stripes, "stripes", "settings.options.wallpaper.transition.stripes"},
    {WallpaperTransition::Vortex, "vortex", "settings.options.wallpaper.transition.vortex"},
    {WallpaperTransition::Wipe, "wipe", "settings.options.wallpaper.transition.wipe"},
    {WallpaperTransition::Zoom, "zoom", "settings.options.wallpaper.transition.zoom"},
};

#include "config/types/shell.h"

struct AccessibilityConfig {
  float uiScale = 1.0F;
  bool highContrast = false;
  bool operator==(const AccessibilityConfig&) const = default;
};

struct Config {
  std::vector<BarConfig> bars;
  std::unordered_map<std::string, WidgetConfig> widgets;
  WallpaperConfig wallpaper;
  BackdropConfig backdrop;
  LockscreenConfig lockscreen;
  DesktopIconsConfig desktopIcons;
  DesktopWidgetsConfig desktopWidgets;
  StorageConfig storage;
  ShellConfig shell;
  OsdConfig osd;
  NotificationConfig notification;
  WeatherConfig weather;
  CalendarConfig calendar;
  SystemConfig system;
  AudioConfig audio;
  BrightnessConfig brightness;
  BatteryConfig battery;
  BluetoothConfig bluetooth;
  KeybindsConfig keybinds;
  NightLightConfig nightlight;
  LocationConfig location;
  IdleConfig idle;
  HooksConfig hooks;
  ThemeConfig theme;
  ControlCenterConfig controlCenter;
  PluginsConfig plugins;
  AccessibilityConfig accessibility;
};

namespace pollen::desktop::config {
  WidgetConfig resolveBarWidget(const Config& config, const BarConfig& bar, const std::string& name);
}

// Which top-level config sections changed across a reload. Default-constructed
// to all-true (conservative: "assume everything changed") so any path that does
// not compute a precise diff still fans the reload out to every subscriber.
struct ConfigChangeSet {
  bool bars = true;
  bool widgets = true;
  bool desktopIcons = true;
  bool desktopWidgets = true;
  bool wallpaper = true;
  bool backdrop = true;
  bool lockscreen = true;
  bool shell = true;
  bool osd = true;
  bool notification = true;
  bool weather = true;
  bool calendar = true;
  bool system = true;
  bool audio = true;
  bool brightness = true;
  bool battery = true;
  bool bluetooth = true;
  bool keybinds = true;
  bool nightlight = true;
  bool location = true;
  bool idle = true;
  bool hooks = true;
  bool theme = true;
  bool controlCenter = true;
  bool plugins = true;
  bool storage = true;
  bool accessibility = true;

  bool any() const noexcept {
    return bars
        || widgets
        || desktopIcons
        || desktopWidgets
        || wallpaper
        || backdrop
        || lockscreen
        || shell
        || osd
        || notification
        || weather
        || calendar
        || system
        || audio
        || brightness
        || battery
        || bluetooth
        || keybinds
        || nightlight
        || location
        || idle
        || hooks
        || theme
        || controlCenter
        || plugins
        || storage
        || accessibility;
  }
};
