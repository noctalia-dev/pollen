#pragma once

#include "config/color_spec.h"
#include "config/config_limits.h"
#include "config/types/bar.h"
#include "config/types/brightness.h"
#include "config/types/dock.h"
#include "config/types/enum_option.h"
#include "config/types/location.h"
#include "config/types/plugins.h"
#include "config/widget_setting_value.h"
#include "core/input/key_chord.h"
#include "core/input/keybind_action.h"
#include "system/sysmon_threshold_profile.h"
#include "ui/style.h"
#include "ui/surface_shadow.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

struct WaylandOutput;

struct ShortcutConfig {
  std::string type;
  bool operator==(const ShortcutConfig&) const = default;
};

enum class SessionActionButtonVariant : std::uint8_t {
  Default,
  Primary,
  Secondary,
  Destructive,
  Outline,
  Ghost,
};

struct SessionPanelActionConfig {
  // "lock" | "logout" | "suspend" | "lock_and_suspend" | "reboot" | "reboot_uefi" | "shutdown" | "command"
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
    // When unset, Noctalia tries a prioritized backend list (systemd/logind/privileged helpers).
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

struct NotificationFilterConfig {
  std::string name;
  bool enabled = true;
  /// Case-insensitive token matched against app name (exact/substring), desktop entry, or category.
  std::string match;
  /// Optional regular expression matched against the notification summary or body.
  std::string matchContent;
  bool showToast = true;
  bool saveHistory = true;
  bool playSound = true;
  bool bypassDnd = false;
  bool allowPermanent = true;
  std::optional<std::int32_t> overrideDuration;
  /// Empty = allow low, normal, and critical. Otherwise only listed urgencies pass this filter.
  std::vector<std::string> allowedUrgencies;

  bool operator==(const NotificationFilterConfig&) const = default;
};

struct IdleConfig {
  std::vector<IdleBehaviorConfig> behaviors;
  /// When > 0, after the compositor reports idle the shell fades a fullscreen overlay (surface color)
  /// from transparent to opaque over this many seconds, then runs `command`. Compositor activity during
  /// the fade cancels. When 0, the idle command runs immediately with no overlay.
  float preActionFadeSeconds = 2.0F;

  bool operator==(const IdleConfig&) const = default;
};

std::vector<ShortcutConfig> defaultControlCenterShortcuts();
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

std::vector<KeyChord> defaultKeybindSet(KeybindAction action);

using ConfigOverrideValue = std::variant<
    bool, std::int64_t, double, std::string, std::vector<std::string>, std::vector<ShortcutConfig>,
    std::vector<SessionPanelActionConfig>, std::vector<IdleBehaviorConfig>, std::vector<NotificationFilterConfig>,
    std::vector<KeyChord>, std::vector<BarCapsuleGroupStyle>>;

// Optional rounded “capsule” behind a bar widget (see `[widget.*] capsule_*` in CONFIG.md).
// Corner shape and edge softness are fixed in the shell code; padding, radius, and border width are configurable.
struct WidgetBarCapsuleSpec {
  bool enabled = false;
  ColorSpec fill = colorSpecFromRole(ColorRole::SurfaceContainer);
  // Opaque group ID (auto-generated). Adjacent widgets in the same section with the same non-empty ID share one
  // shell and inherit the group's `BarCapsuleGroupStyle`.
  std::string group;
  // Set only when `capsule_border` is present and non-empty in config; otherwise no outline.
  std::optional<ColorSpec> border;
  // Outline thickness in logical pixels before content-scale (see `capsule_border_width` / bar default).
  float borderWidth = Style::borderWidth;
  // Icon + primary label color when the capsule is visible; unset = widget defaults.
  std::optional<ColorSpec> foreground;
  // Inner padding in logical pixels before content-scale (see `capsule_padding` / bar default).
  float padding = Style::barCapsulePadding;
  // Corner radius in logical pixels before content-scale; unset means automatic pill radius.
  std::optional<float> radius;
  // Capsule background opacity multiplier (0.0–1.0).
  float opacity = 1.0F;
  bool hoverHighlight = true;
  // Accordion mode (capsule groups only): collapse to the first member; hover expands.
  bool accordion = false;
  BarAccordionDirection accordionDirection = BarAccordionDirection::End;
  // Accordion unfold animation time in milliseconds; unset means kBarRevealDurationMs.
  std::optional<float> accordionDurationMs;
  // Accordion hover time in milliseconds before unfolding starts; unset means kBarRevealDelayMs, 0 reacts at once.
  std::optional<float> accordionDelayMs;
  // Gap between group members; unset inherits the bar's widget_spacing. Meaningless for single widgets.
  std::optional<float> widgetSpacing;

  bool operator==(const WidgetBarCapsuleSpec&) const = default;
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
  std::optional<std::int64_t> labelFontWeight;
  std::string labelFontFamily;
  std::string customLabel;
  bool showGlyph = true;
  WidgetBarCapsuleSpec capsule;
  std::string scrollRepeat = "auto";
  bool enableScroll = true;
};

struct WidgetConfig {
  std::string type; // widget type (e.g. "clock", "spacer"); defaults to the entry name
  std::unordered_map<std::string, WidgetSettingValue> settings;
  std::unordered_map<std::string, std::unordered_map<std::string, std::string>> tables;

  const WidgetSettingValue* findSetting(const std::string& key) const;
  std::string getString(const std::string& key, const std::string& fallback = {}) const;
  double getDouble(const std::string& key, double fallback = 0.0) const;
  bool getBool(const std::string& key, bool fallback = false) const;
  ColorSpec getColorSpec(const std::string& key, const ColorSpec& fallback, std::string_view context = {}) const;
  std::optional<ColorSpec> getOptionalColorSpec(const std::string& key, std::string_view context = {}) const;
  bool hasSetting(const std::string& key) const;

  bool operator==(const WidgetConfig&) const = default;
};

// Merges `[bar.*]` capsule defaults with `[widget.*]` overrides (see CONFIG.md). Size/style fields such as
// `radius` are populated even when `enabled` is false so widgets can reuse capsule styling internally.
WidgetBarCapsuleSpec resolveWidgetBarCapsuleSpec(const BarConfig& bar, const WidgetConfig* widget);
CommonWidgetOptions resolveCommonWidgetOptions(
    const BarConfig& bar, const WidgetConfig* widget, std::string_view widgetType, float barScale
);

// Returns the group for `id` on this bar, or nullptr if `id` is empty or unregistered.
const BarCapsuleGroupStyle* findBarCapsuleGroupStyle(const BarConfig& bar, const std::string& id);

// Builds the capsule spec a group's member widgets render with (style taken from the group).
WidgetBarCapsuleSpec capsuleSpecFromGroup(const BarConfig& bar, const BarCapsuleGroupStyle& group);

// Group ids the scope's lanes reference. A monitor override with no capsule_group of its own reads
// the bar's array, so its lanes belong to the bar scope's reference set.
std::set<std::string> capsuleGroupRefsForBarScope(const BarConfig& bar);
std::set<std::string> capsuleGroupRefsForMonitorScope(const BarConfig& bar, const BarMonitorOverride& monitorOverride);

// Rebuilds an overriding capsule_group array against the config-file array, in file order: an
// overridden group keeps its edited style, a file group the lanes reference again comes back, and a
// GUI-created group survives only while a lane still references it (nothing can reach it otherwise).
std::vector<BarCapsuleGroupStyle> reconcileCapsuleGroups(
    const std::vector<BarCapsuleGroupStyle>& current, const std::vector<BarCapsuleGroupStyle>& base,
    const std::set<std::string>& referenced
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
  float blurIntensity = 0.5F;
  float tintIntensity = 0.3F;

  bool operator==(const BackdropConfig&) const = default;
};

struct LockscreenConfig {
  // TODO: decide final ownership (pollen-desktop [session] vs pollen-greeter) once pollen-greeter lands;
  // visual fields below (transitionDurationMs..monitors) are deferred with it.
  bool enabled = true;
  // Lock on PrepareForSleep (lid close / systemctl suspend) via logind sleep-delay inhibit.
  // Distinct from idle/session lock_and_suspend actions.
  bool lockBeforeSuspend = true;
  bool dnd = false;
  // Opt-in convenience window: allow passwordless unlock for this many seconds
  // after locking on any keypress or mouse movement beyond 5px. Defaults to 0
  // (disabled) so existing configurations keep requiring authentication; grace is
  // additionally revoked on sleep transitions (PrepareForSleep, Lock & Suspend)
  // and on logind resume as a defense in depth.
  int gracePeriodSeconds = 0;
  float transitionDurationMs = 1500.0F;
  float edgeSmoothness = 0.3F;
  float blurIntensity = 0.5F;
  float tintIntensity = 0.3F;
  ColorSpec tintColor = colorSpecFromRole(ColorRole::Surface);
  std::string wallpaper;
  std::vector<std::string> monitors;

  bool operator==(const LockscreenConfig&) const = default;
};

inline bool isLockScreenEnabled(const LockscreenConfig& lockscreen) noexcept { return lockscreen.enabled; }

inline bool shouldLockBeforeSuspend(const LockscreenConfig& lockscreen) noexcept {
  return lockscreen.enabled && lockscreen.lockBeforeSuspend;
}

struct DesktopWidgetsGridState {
  bool visible = true;
  std::int32_t cellSize = 16;
  std::int32_t majorInterval = 4;

  bool operator==(const DesktopWidgetsGridState&) const = default;
};

struct DesktopWidgetState {
  std::string id;
  std::string type = "clock";
  std::string outputName;
  float cx = 0.0F;
  float cy = 0.0F;
  // Logical output size the position was last stored against. Zero denotes a
  // legacy position whose reference size has not been recorded yet.
  float placementWidth = 0.0F;
  float placementHeight = 0.0F;
  // Box size of the widget's grid tile, in logical px. 0 means "unsized": the tile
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

struct DesktopWidgetsConfig {
  bool enabled = true;
  std::int32_t schemaVersion = 2;
  DesktopWidgetsGridState grid;
  std::vector<DesktopWidgetState> widgets;

  bool operator==(const DesktopWidgetsConfig&) const = default;
};

struct LockscreenWidgetsConfig {
  bool enabled = false;
  std::int32_t schemaVersion = 2;
  DesktopWidgetsGridState grid;
  std::vector<DesktopWidgetState> widgets;

  bool operator==(const LockscreenWidgetsConfig&) const = default;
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
  float backgroundOpacity = 0.97F;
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
  std::string layer = "overlay"; // top | overlay
  float scale = 1.0F;
  std::int32_t width = kDefaultWidth;
  float backgroundOpacity = 0.97F; // toast card background alpha (0.0–1.0)
  bool border = true;              // outline around toast cards
  ColorSpec borderColor = colorSpecFromRole(ColorRole::OutlineVariant);
  float borderWidth = Style::borderWidth;
  bool followFocusedOutput = false;
  int offsetX = 20; // absolute horizontal margin from the screen edge
  int offsetY = 8;  // absolute vertical margin from the screen edge
  std::vector<std::string> monitors;
  bool newestOnEdge = false;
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

enum class StorageKeySource : std::uint8_t {
  SecretService = 0,
  File = 1,
};

enum class PasswordMaskStyle : std::uint8_t {
  CircleFilled = 0,
  RandomIcons = 1,
};

constexpr EnumOption<PasswordMaskStyle> kPasswordMaskStyles[] = {
    {PasswordMaskStyle::CircleFilled, "default", "settings.options.shell.password-style.filled-circles"},
    {PasswordMaskStyle::RandomIcons, "random", "settings.options.shell.password-style.random-icons"},
};

constexpr EnumOption<ShadowDirection> kShadowDirections[] = {
    {ShadowDirection::Center, "center", "settings.options.shell.shadow-direction.center"},
    {ShadowDirection::Down, "down", "settings.options.shell.shadow-direction.down"},
    {ShadowDirection::Up, "up", "settings.options.shell.shadow-direction.up"},
    {ShadowDirection::Left, "left", "settings.options.shell.shadow-direction.left"},
    {ShadowDirection::Right, "right", "settings.options.shell.shadow-direction.right"},
    {ShadowDirection::DownLeft, "down_left", "settings.options.shell.shadow-direction.down-left"},
    {ShadowDirection::DownRight, "down_right", "settings.options.shell.shadow-direction.down-right"},
    {ShadowDirection::UpLeft, "up_left", "settings.options.shell.shadow-direction.up-left"},
    {ShadowDirection::UpRight, "up_right", "settings.options.shell.shadow-direction.up-right"},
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
  std::string fontFamily; // empty = system font (gtk-font-name), else fontconfig sans-serif
  std::string lang;       // empty = auto-detect from $LC_ALL/$LC_MESSAGES/$LANG
  std::string timeFormat = "{:%H:%M}";
  std::string dateFormat = "%A, %x";
  bool offlineMode = false;
  /// Bar name panels attach to when opened without a source bar (IPC, shortcuts, dock).
  /// Empty keeps per-source resolution (widget click bar, else first enabled bar).
  std::string panelAnchorBar;
  /// Resolve and show the connection's external (WAN) IP in the Control Center network tab.
  bool externalIpEnabled = false;
  bool telemetryEnabled = false;
  bool setupWizardEnabled = true;
  bool niriOverviewTypeToLaunchEnabled = false;
  bool umbrielOverviewTypeToLaunchEnabled = false;
  bool umbrielAudioProviderEnabled = false;
  bool umbrielOverviewCloseOnLaunchEnabled = false;
  PasswordMaskStyle passwordMaskStyle = PasswordMaskStyle::CircleFilled;
  /// Readline-style editing shortcuts in every text input (Ctrl+A moves to the start instead of selecting all).
  bool readlineShortcuts = false;
  AnimationConfig animation;
  std::string avatarPath;
  bool circularAvatar = true;
  bool settingsShowAdvanced = true;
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

struct WeatherConfig {
  bool enabled = true;
  bool effects = true;
  std::int32_t refreshMinutes = 30;
  std::string unit = "metric";

  bool operator==(const WeatherConfig&) const = default;
};

struct StorageConfig {
  StorageKeySource keySource = StorageKeySource::SecretService;
  std::string keyFile;

  bool operator==(const StorageConfig&) const = default;
};

enum class CalendarCredentialSource : std::uint8_t {
  SecretService = 0,
  File = 1,
};

struct CalendarConfig {
  // A single connected account. Google refresh tokens and Secret Service-backed CalDAV passwords
  // are not stored here. id must be [a-z0-9_] because it identifies durable credential records.
  struct Account {
    std::string id;
    std::string type; // "google" | "caldav" | "ics" | "vdir"
    std::string displayName;
    std::string color;                  // optional "#rrggbb" override
    std::string provider;               // "icloud" | "custom" (caldav only)
    std::string serverUrl;              // CalDAV discovery root (custom only; provider presets own theirs)
    std::string username;               // CalDAV login (caldav only)
    std::vector<std::string> calendars; // discovered collection ids; empty = all
    CalendarCredentialSource credentialSource = CalendarCredentialSource::SecretService; // CalDAV only
    std::string passwordFile;   // required for file-backed CalDAV credentials
    std::string clientCertFile; // optional mTLS client certificate, PEM (caldav only)
    std::string clientKeyFile;  // optional mTLS client key, PEM (caldav only)
    std::string path;           // directory path for vdir/local accounts

    bool operator==(const Account&) const = default;
  };

  // Event reminder notifications. Gated by CalendarConfig::enabled.
  struct Reminders {
    bool enabled = true;
    // Honor per-event reminders (VALARM triggers, Google reminder overrides). When false, every
    // event uses defaultLeadMinutes instead.
    bool useEventReminders = true;
    // Fallback lead for events that carry no reminder of their own. 0 = notify at event start.
    std::int32_t defaultLeadMinutes = 10;
    // "HH:MM" local time for the once-a-day all-day event digest; empty disables it.
    std::string allDayDigestTime = "09:00";

    bool operator==(const Reminders&) const = default;
  };

  bool enabled = false;
  bool dedupeEvents = false; // collapse an occurrence that appears in more than one calendar, across accounts too
  std::vector<std::string> dedupeIgnorePatterns; // regexes stripped from a title before two events are compared
  std::int32_t refreshMinutes = 15;
  std::string eventDateFormat = "%A %e %B";
  std::string eventTimeFormat = "%H:%M";
  Reminders reminders;
  std::vector<Account> accounts;

  bool operator==(const CalendarConfig&) const = default;
};

struct SystemConfig {
  struct MonitorConfig {
    // A poll value of 0 disables that metric entirely (no sampling, no wakeups);
    // any non-zero value is clamped to [kMinPollSeconds, kMaxPollSeconds].
    static constexpr float kDisabledPollSeconds = 0.0F;
    static constexpr float kMinPollSeconds = 1.0F;
    static constexpr float kMaxPollSeconds = 120.0F;

    bool enabled = true;
    std::string cpuTempSensorPath;
    float cpuPollSeconds = 2.0F;
    // GPU probes only run while something displays a GPU stat (SystemMonitorService retain counts),
    // so an idle machine never wakes a discrete GPU. Set to 0 to stop probing it entirely.
    float gpuPollSeconds = 5.0F;
    float memoryPollSeconds = 2.0F;
    float networkPollSeconds = 3.0F;
    float diskPollSeconds = 10.0F;
    double cpuUsageActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::CpuUsage).activityDefault;
    double cpuUsageCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::CpuUsage).criticalDefault;
    double cpuTempActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::CpuTemp).activityDefault;
    double cpuTempCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::CpuTemp).criticalDefault;
    double cpuFreqActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::CpuFreq).activityDefault;
    double cpuFreqCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::CpuFreq).criticalDefault;
    double gpuTempActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::GpuTemp).activityDefault;
    double gpuTempCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::GpuTemp).criticalDefault;
    double gpuUsageActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::GpuUsage).activityDefault;
    double gpuUsageCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::GpuUsage).criticalDefault;
    double gpuVramActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::GpuVram).activityDefault;
    double gpuVramCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::GpuVram).criticalDefault;
    double ramPctActivityThreshold = noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::RamPct).activityDefault;
    double ramPctCriticalThreshold = noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::RamPct).criticalDefault;
    double swapPctActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::SwapPct).activityDefault;
    double swapPctCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::SwapPct).criticalDefault;
    double diskUsedPctActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::DiskUsedPct).activityDefault;
    double diskUsedPctCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::DiskUsedPct).criticalDefault;
    double diskUsedActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::DiskUsed).activityDefault;
    double diskUsedCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::DiskUsed).criticalDefault;
    double diskFreePctActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::DiskFreePct).activityDefault;
    double diskFreePctCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::DiskFreePct).criticalDefault;
    double diskFreeActivityThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::DiskFree).activityDefault;
    double diskFreeCriticalThreshold =
        noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::DiskFree).criticalDefault;
    double netRxActivityThreshold = noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::NetRx).activityDefault;
    double netRxCriticalThreshold = noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::NetRx).criticalDefault;
    double netTxActivityThreshold = noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::NetTx).activityDefault;
    double netTxCriticalThreshold = noctalia::sysmon::thresholdProfile(noctalia::sysmon::Stat::NetTx).criticalDefault;

    bool operator==(const MonitorConfig&) const = default;
  };

  MonitorConfig monitor;

  bool operator==(const SystemConfig&) const = default;
};

struct AudioConfig {
  std::vector<std::string> applicationVolumeSinks;
  bool colorizeIcons = false;
  bool enableOverdrive = false;
  bool enableSounds = true;
  bool enableVolumeSounds = true;
  bool enableNotificationSounds = true;
  bool enablePowerSounds = true;
  bool enableScreenshotSounds = true;
  float soundVolume = 0.5F;
  std::string soundTheme = "freedesktop";
  std::int32_t spectrumFrameRate = 60;

  bool operator==(const AudioConfig&) const = default;
};

// Normalized volume ceiling: overdrive raises it to 150%.
inline float maxAudioVolume(const AudioConfig& audio) noexcept { return audio.enableOverdrive ? 1.5F : 1.0F; }

struct BatteryDeviceWarningThreshold {
  std::string selector;
  // 0 disables the low-battery warning notification and widget warning state for this device.
  std::int32_t warningThreshold = 10;

  bool operator==(const BatteryDeviceWarningThreshold&) const = default;
};

struct BatteryConfig {
  // 0 disables the low-battery warning notification and widget warning state by default.
  std::int32_t warningThreshold = 10;
  std::vector<BatteryDeviceWarningThreshold> deviceThresholds;

  bool operator==(const BatteryConfig&) const = default;
};

struct BluetoothConfig {
  // Connect paired, trusted devices when Bluetooth turns on, at startup, and after resume.
  bool connectWhenEnabled = false;
  // Show a notification when a Bluetooth device connects or disconnects.
  bool connectionNotifications = false;

  bool operator==(const BluetoothConfig&) const = default;
};

struct KeybindsConfig {
  std::vector<KeyChord> validate;
  std::vector<KeyChord> cancel;
  std::vector<KeyChord> left;
  std::vector<KeyChord> right;
  std::vector<KeyChord> up;
  std::vector<KeyChord> down;
  std::vector<KeyChord> tabNext;
  std::vector<KeyChord> tabPrevious;
  std::vector<KeyChord> categoryNext;
  std::vector<KeyChord> categoryPrevious;
  std::vector<KeyChord> deleteEntry;
  std::vector<KeyChord> copy;
  std::vector<KeyChord> save;
  std::vector<KeyChord> selectAll;

  bool operator==(const KeybindsConfig&) const = default;
};

struct NightLightConfig {
  // Day temperature must be higher than night temperature by at least this much.
  static constexpr std::int32_t kTemperatureMin = 1000;
  static constexpr std::int32_t kTemperatureMax = 10000;
  static constexpr std::int32_t kTemperatureGap = 100;

  bool enabled = false;
  bool force = false;
  std::int32_t dayTemperature = 6500;
  std::int32_t nightTemperature = 4000;

  bool operator==(const NightLightConfig&) const = default;
};

enum class HookKind : std::uint8_t {
  Started = 0,
  WallpaperChanged,
  ColorsChanged,
  ThemeModeChanged,
  SessionLocked,
  SessionUnlocked,
  LoggingOut,
  Rebooting,
  ShuttingDown,
  WifiEnabled,
  WifiDisabled,
  BluetoothEnabled,
  BluetoothDisabled,
  BatteryCharging,
  BatteryDischarging,
  BatteryPlugged,
  BatteryPercentageChanged,
  PowerProfileChanged,
  Count
};

constexpr EnumOption<HookKind> kHookKinds[] = {
    {HookKind::Started, "started", ""},
    {HookKind::WallpaperChanged, "wallpaper_changed", ""},
    {HookKind::ColorsChanged, "colors_changed", ""},
    {HookKind::ThemeModeChanged, "theme_mode_changed", ""},
    {HookKind::SessionLocked, "session_locked", ""},
    {HookKind::SessionUnlocked, "session_unlocked", ""},
    {HookKind::LoggingOut, "logging_out", ""},
    {HookKind::Rebooting, "rebooting", ""},
    {HookKind::ShuttingDown, "shutting_down", ""},
    {HookKind::WifiEnabled, "wifi_enabled", ""},
    {HookKind::WifiDisabled, "wifi_disabled", ""},
    {HookKind::BluetoothEnabled, "bluetooth_enabled", ""},
    {HookKind::BluetoothDisabled, "bluetooth_disabled", ""},
    {HookKind::BatteryCharging, "battery_charging", ""},
    {HookKind::BatteryDischarging, "battery_discharging", ""},
    {HookKind::BatteryPlugged, "battery_plugged", ""},
    {HookKind::BatteryPercentageChanged, "battery_percentage_changed", ""},
    {HookKind::PowerProfileChanged, "power_profile_changed", ""},
};

static_assert(sizeof(kHookKinds) / sizeof(kHookKinds[0]) == static_cast<std::size_t>(HookKind::Count));

struct HooksConfig {
  std::array<std::vector<std::string>, static_cast<std::size_t>(HookKind::Count)> commands{};

  bool operator==(const HooksConfig&) const = default;
};

std::string_view hookKindKey(HookKind kind);

enum class PaletteSource : std::uint8_t {
  Builtin = 0,
  Wallpaper = 1,
  Community = 2,
  Custom = 3,
};

constexpr EnumOption<PaletteSource> kPaletteSources[] = {
    {PaletteSource::Builtin, "builtin", "settings.options.theme.source.built-in"},
    {PaletteSource::Wallpaper, "wallpaper", "settings.options.theme.source.wallpaper"},
    {PaletteSource::Community, "community", "settings.options.theme.source.community"},
    {PaletteSource::Custom, "custom", "settings.options.theme.source.custom"},
};

enum class ThemeMode : std::uint8_t {
  Dark = 0,
  Light = 1,
  Auto = 2,
};

constexpr EnumOption<ThemeMode> kThemeModes[] = {
    {ThemeMode::Dark, "dark", "settings.options.theme.mode.dark"},
    {ThemeMode::Light, "light", "settings.options.theme.mode.light"},
    {ThemeMode::Auto, "auto", "common.states.auto"},
};

// Noctalia's own light/dark mode. `follow` tracks [theme].mode, which always drives apps
// (templates and the GTK color scheme); the other values pin the shell independently.
enum class ShellThemeMode : std::uint8_t {
  Follow = 0,
  Dark = 1,
  Light = 2,
  Auto = 3,
};

constexpr EnumOption<ShellThemeMode> kShellThemeModes[] = {
    {ShellThemeMode::Follow, "follow", "settings.options.theme.shell-mode.follow"},
    {ShellThemeMode::Dark, "dark", "settings.options.theme.mode.dark"},
    {ShellThemeMode::Light, "light", "settings.options.theme.mode.light"},
    {ShellThemeMode::Auto, "auto", "common.states.auto"},
};

// How wallpaper-generated themes pick their ANSI colors. `palette` takes them from the scheme
// roles so they match the wallpaper; `standard` keeps canonical red, green, yellow hues.
enum class TerminalColors : std::uint8_t {
  Palette = 0,
  Standard = 1,
};

constexpr EnumOption<TerminalColors> kTerminalColorsOptions[] = {
    {TerminalColors::Palette, "palette", "settings.options.theme.terminal-colors.palette"},
    {TerminalColors::Standard, "standard", "settings.options.theme.terminal-colors.standard"},
};

struct WallpaperFavorite {
  std::string path; // Expanded and normalized; the identity used for matching.
  // Path as written in config (may contain ~ or $VAR), written back on save so favorites stay portable.
  // Empty for favorites added at runtime.
  std::string configuredPath;
  std::optional<ThemeMode> themeMode;
  std::optional<PaletteSource> paletteSource;
  std::string builtinPalette;
  std::string communityPalette;
  std::string customPalette;
  std::string wallpaperScheme;

  bool operator==(const WallpaperFavorite&) const = default;
};

enum class ControlCenterSidebarMode : std::uint8_t {
  Full = 0,
  Compact = 1,
  None = 2,
};

constexpr EnumOption<ControlCenterSidebarMode> kControlCenterSidebarModes[] = {
    {ControlCenterSidebarMode::Full, "full", "settings.options.control-center.sidebar.full"},
    {ControlCenterSidebarMode::Compact, "compact", "settings.options.control-center.sidebar.compact"},
    {ControlCenterSidebarMode::None, "none", "settings.options.control-center.sidebar.none"},
};

struct ThemeConfig {
  struct TemplateColorConfig {
    std::string name;
    std::string color;
    std::string color_dark;
    std::string color_light;
    bool blend = true;

    bool operator==(const TemplateColorConfig&) const = default;
  };

  struct TemplateInputPathModesConfig {
    std::string dark;
    std::string light;

    bool operator==(const TemplateInputPathModesConfig&) const = default;
  };

  struct TemplateCompareColorConfig {
    std::string name;
    std::string color;

    bool operator==(const TemplateCompareColorConfig&) const = default;
  };

  struct UserTemplateConfig {
    std::string id;
    bool enabled = true;
    std::string inputPath;
    std::optional<TemplateInputPathModesConfig> inputPathModes;
    std::vector<std::string> outputPaths;
    std::string outputPathDynamic;
    std::string requiresPath;
    std::string compareTo;
    std::vector<TemplateCompareColorConfig> colorsToCompare;
    std::string preHook;
    std::string postHook;
    std::string postAction;
    int index = 0;
    // False runs post_hook inline, serialized against other hooks of the same run.
    bool hookAsync = true;

    bool operator==(const UserTemplateConfig&) const = default;
  };

  struct TemplatesConfig {
    bool enableBuiltinTemplates = true;
    std::vector<std::string> builtinIds;
    bool enableCommunityTemplates = true;
    std::vector<std::string> communityIds;
    std::vector<TemplateColorConfig> customColors;
    std::vector<UserTemplateConfig> userTemplates;

    bool operator==(const TemplatesConfig&) const = default;
  };

  PaletteSource source = PaletteSource::Builtin;
  std::string builtinPalette = "Noctalia";
  std::string communityPalette = "Oxocarbon";
  std::string customPalette;
  std::string wallpaperScheme = "m3-content";
  ThemeMode mode = ThemeMode::Dark;
  ShellThemeMode shellMode = ShellThemeMode::Follow;
  bool pureBlackDark = false;
  TerminalColors terminalColors = TerminalColors::Palette;
  bool syncColorScheme = true;
  TemplatesConfig templates;

  bool operator==(const ThemeConfig&) const = default;
};

// The theme mode Noctalia's own surfaces run in, still expressed as a ThemeMode so `auto`
// keeps resolving against the day/night schedule.
constexpr ThemeMode shellThemeMode(const ThemeConfig& theme) noexcept {
  switch (theme.shellMode) {
  case ShellThemeMode::Dark:
    return ThemeMode::Dark;
  case ShellThemeMode::Light:
    return ThemeMode::Light;
  case ShellThemeMode::Auto:
    return ThemeMode::Auto;
  case ShellThemeMode::Follow:
    break;
  }
  return theme.mode;
}

struct ControlCenterConfig {
  static constexpr std::int32_t kDefaultWidth = 700;

  struct CalendarTabConfig {
    bool showEventsCard = true;
    bool showWeekNumbers = false;
    bool showEventsLocation = false;
    bool hidePastEvents = false; // false keeps every finished event in today's list
    // With hidePastEvents, hide today's events that ended more than this many minutes ago. 0 = as soon as they end.
    std::int32_t pastEventsThresholdMinutes = 30;
    bool operator==(const CalendarTabConfig&) const = default;
  };

  struct MediaTabConfig {
    bool showVisualizer = true;
    bool operator==(const MediaTabConfig&) const = default;
  };

  std::vector<ShortcutConfig> shortcuts;
  std::vector<std::string> hiddenTabs; // tab keys (see kTabs) the user has hidden; empty = all available shown
  ControlCenterSidebarMode sidebarMode = ControlCenterSidebarMode::Compact;
  ControlCenterSidebarMode sidebarSectionMode = ControlCenterSidebarMode::Compact;
  std::int32_t width = kDefaultWidth; // full-sidebar logical width; compact/none modes scale down from this
  bool showShortcutLabels = true;
  bool showSessionButton = true;
  bool showAvatarBorder = true;
  CalendarTabConfig calendarTab;
  MediaTabConfig mediaTab;
  bool operator==(const ControlCenterConfig&) const = default;
};

// A plugin source: where plugin code comes from. `Git` is a repo URL the host
// caches, updates, and exports plugin runtime files from; `Path` is an
// immutable local directory (e.g. a Nix store path) the host treats read-only
// (update/auto-update/remove are no-ops).

struct AccessibilityConfig {
  float uiScale = 1.0F;
  float fontScale = 1.0F; // multiplies all shell text, on top of ui_scale and bar font_scale
  bool highContrast = false;
  bool operator==(const AccessibilityConfig&) const = default;
};

struct HotCornersConfig {
  bool enabled = false;
  // Hold time in the corner before the action runs. 0 = trigger immediately on enter.
  std::int32_t delayMs = 0;

  struct Corner {
    std::string action = "none";
    std::string command;
    bool operator==(const Corner&) const = default;
  };

  Corner topLeft;
  Corner topRight;
  Corner bottomLeft;
  Corner bottomRight;

  bool operator==(const HotCornersConfig&) const = default;
};

struct Config {
  std::vector<BarConfig> bars;
  std::unordered_map<std::string, WidgetConfig> widgets;
  WallpaperConfig wallpaper;
  BackdropConfig backdrop;
  LockscreenConfig lockscreen;
  LockscreenWidgetsConfig lockscreenWidgets;
  DockConfig dock;
  DesktopWidgetsConfig desktopWidgets;
  HotCornersConfig hotCorners;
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
// Which top-level config sections changed across a reload. Default-constructed
// to all-true (conservative: "assume everything changed") so any path that does
// not compute a precise diff still fans the reload out to every subscriber.
struct ConfigChangeSet {
  bool bars = true;
  bool widgets = true;
  bool desktopWidgets = true;
  bool lockscreenWidgets = true;
  bool wallpaper = true;
  bool backdrop = true;
  bool lockscreen = true;
  bool dock = true;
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
  bool hotCorners = true;
  bool storage = true;
  bool accessibility = true;

  bool any() const noexcept {
    return bars
        || widgets
        || desktopWidgets
        || lockscreenWidgets
        || wallpaper
        || backdrop
        || lockscreen
        || dock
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
        || hotCorners
        || storage
        || accessibility;
  }
};

// Per-section diff using the same comparison semantics as configEqual()
// (bars/widgets/desktop widgets get their specialized comparators). Implemented
// in config_overrides.cpp alongside those comparators.
ConfigChangeSet computeConfigChangeSet(const Config& prev, const Config& next);
