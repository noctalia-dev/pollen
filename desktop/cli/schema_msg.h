#pragma once

#include "cli/schema.h"
#include "pollen-desktop-ipc/commands.h"
#include "theme/scheme.h"

#include <array>
#include <string_view>

namespace pollen::desktop::cli {

  inline constexpr std::array<std::string_view, 10> kBuiltinPaletteNames{
      "Ayu", "Catppuccin", "Dracula", "Eldritch", "Gruvbox", "Kanagawa", "Nord", "Pollen", "Rosé Pine", "Tokyo-Night",
  };

  inline constexpr std::array kMsgColorSchemeSetBuiltinPositionals{
      Positional{"name", {}, kBuiltinPaletteNames, true, false, false},
  };
  inline constexpr std::array kMsgColorSchemeSetWallpaperPositionals{
      Positional{"name", {}, pollen::desktop::theme::kSchemeNames, true, false, false},
  };
  inline constexpr std::array kMsgColorSchemeSetCommunityPositionals{
      Positional{"name", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgColorSchemeSetCustomPositionals{
      Positional{"name", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgColorSchemeSetSubcommands{
      Command{"builtin", "Use a built-in palette", {}, {}, {}, kMsgColorSchemeSetBuiltinPositionals, {}, false},
      Command{
          "wallpaper", "Use a wallpaper generator scheme", {}, {}, {}, kMsgColorSchemeSetWallpaperPositionals, {}, false
      },
      Command{"community", "Use a community palette", {}, {}, {}, kMsgColorSchemeSetCommunityPositionals, {}, false},
      Command{"custom", "Use a custom palette", {}, {}, {}, kMsgColorSchemeSetCustomPositionals, {}, false},
  };

  inline constexpr std::array kMsgPluginEnablePositionals{
      Positional{"author/plugin", {}, {}, true, false, false, "plugins_disabled"},
  };
  inline constexpr std::array kMsgPluginDisablePositionals{
      Positional{"author/plugin", {}, {}, true, false, false, "plugins_enabled"},
  };
  inline constexpr std::array kMsgPluginSourceUpdatePositionals{
      Positional{"name", {}, {}, true, false, false},
  };
  inline constexpr std::array<std::string_view, 2> kMsgPluginSourceKindChoices{"git", "path"};
  inline constexpr std::array kMsgPluginSourceAddPositionals{
      Positional{"name", {}, {}, true, false, false},
      Positional{"kind", {}, kMsgPluginSourceKindChoices, true, false, false},
      Positional{"location", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgPluginSourceRemovePositionals{
      Positional{"name", {}, {}, true, false, false},
  };

  inline constexpr std::array<std::string_view, 7> kMsgBarAutoHideSetStateChoices{"on",    "off", "smart", "true",
                                                                                  "false", "1",   "0"};
  inline constexpr std::array<std::string_view, 3> kMsgBarLayerSetLayerChoices{"top", "overlay", "auto"};
  inline constexpr std::array<std::string_view, 2> kMsgEffectsProfileSetKindChoices{"output", "input"};
  inline constexpr std::array<std::string_view, 4> kMsgLogLevelSetLevelChoices{"debug", "info", "warn", "error"};
  inline constexpr std::array<std::string_view, 6> kMsgNotificationDndSetStateChoices{"on",    "off", "true",
                                                                                      "false", "1",   "0"};
  inline constexpr std::array<std::string_view, 2> kMsgDirectionChoices{"next", "previous"};
  inline constexpr std::array<std::string_view, 3> kMsgThemeModeSetModeChoices{"dark", "light", "auto"};

  inline constexpr std::array kMsgAnnotatePositionals{
      Positional{"path", "Image file to annotate instead of the live screen", {}, false, false, true},
  };
  inline constexpr std::array kMsgBarAutoHideSetPositionals{
      Positional{"state", {}, kMsgBarAutoHideSetStateChoices, true, false, false},
      Positional{"bar-name", {}, {}, false, false, false},
      Positional{"monitor-selector", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgBarHidePositionals{
      Positional{"bar-name", {}, {}, false, false, false},
      Positional{"monitor-selector", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgBarLayerSetPositionals{
      Positional{"layer", {}, kMsgBarLayerSetLayerChoices, true, false, false},
      Positional{"bar-name", {}, {}, false, false, false},
      Positional{"monitor-selector", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgBarReserveTogglePositionals{
      Positional{"bar-name", {}, {}, false, false, false},
      Positional{"monitor-selector", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgBarShowPositionals{
      Positional{"bar-name", {}, {}, false, false, false},
      Positional{"monitor-selector", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgBarTogglePositionals{
      Positional{"bar-name", {}, {}, false, false, false},
      Positional{"monitor-selector", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgBrightnessDownPositionals{
      Positional{"target", {}, {}, false, false, false},
      Positional{"step", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgBrightnessOsdPositionals{
      Positional{"value", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgBrightnessSetPositionals{
      Positional{"target", {}, {}, false, false, false},
      Positional{"value", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgBrightnessUpPositionals{
      Positional{"target", {}, {}, false, false, false},
      Positional{"step", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgClipboardCopyPositionals{
      Positional{"text", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgConfigGetPositionals{
      Positional{"path", "Dotted config path (e.g. theme.mode)", {}, true, false, false},
  };
  inline constexpr std::array kMsgConfigSetPositionals{
      Positional{"path", "Dotted config path (e.g. theme.mode)", {}, true, false, false},
      Positional{"value", "TOML value; quote strings (e.g. \"'light'\")", {}, true, false, false},
  };
  inline constexpr std::array kMsgEffectsProfileSetPositionals{
      Positional{"kind", {}, kMsgEffectsProfileSetKindChoices, true, false, false},
      Positional{"profile", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgKeyboardBacklightOsdPositionals{
      Positional{"value", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgKeyboardBacklightSetPositionals{
      Positional{"value", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgLogLevelSetPositionals{
      Positional{"level", {}, kMsgLogLevelSetLevelChoices, true, false, false},
  };
  inline constexpr std::array kMsgMediaVolumeStepPositionals{
      Positional{"step", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgMediaVolumeSetPositionals{
      Positional{"value", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgMicVolumeDownPositionals{
      Positional{"step", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgMicVolumeOsdPositionals{
      Positional{"value", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgMicVolumeSetPositionals{
      Positional{"value", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgMicVolumeUpPositionals{
      Positional{"step", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgNightlightTemperatureSetPositionals{
      Positional{"kelvin", "Temperature in Kelvin (1000-10000)", {}, true, false, false},
  };
  inline constexpr std::array kMsgNotificationDndSetPositionals{
      Positional{"state", {}, kMsgNotificationDndSetStateChoices, true, false, false},
  };
  inline constexpr std::array<std::string_view, 3> kUrgencies{"low", "normal", "critical"};
  inline constexpr std::array kMsgNotificationShowFlags{
      Flag{"--app-name", {}, "<name>", "Application name"},
      Flag{"--category", {}, "<category>", "Notification category"},
      Flag{"--desktop-entry", {}, "<id>", "Desktop entry ID"},
      Flag{"--icon", {}, "<icon>", "Notification icon"},
      Flag{"--timeout-ms", {}, "<ms>", "Timeout in milliseconds (0 to 2147483647)"},
      Flag{"--urgency", {}, "<level>", "Low, normal, or critical", kUrgencies},
  };
  inline constexpr std::array kMsgNotificationShowPositionals{
      Positional{"summary", {}, {}, true, false, false},
      Positional{"body", {}, {}, false, false, true},
  };
  inline constexpr std::array kMsgOsdShowPositionals{
      Positional{"icon", {}, {}, true, false, false},
      Positional{"value", "Text shown next to the icon", {}, false, false, true},
  };
  inline constexpr std::array kMsgPanelClosePositionals{
      Positional{"id", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgPanelOpenPositionals{
      Positional{"id", {}, {}, true, false, false},
      Positional{"context", {}, {}, false, false, true},
  };
  inline constexpr std::array kMsgPanelTogglePositionals{
      Positional{"id", {}, {}, true, false, false},
      Positional{"context", {}, {}, false, false, true},
  };
  inline constexpr std::array kMsgPluginDispatchPositionals{
      Positional{"author/plugin:entry", {}, {}, true, false, false, "plugin_prefix"},
      Positional{"target[:bar-name]", {}, {}, true, false, false},
      Positional{"event", {}, {}, true, false, false},
      Positional{"payload", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgPowerCyclePositionals{
      Positional{"direction", {}, kMsgDirectionChoices, false, false, false},
  };
  inline constexpr std::array kMsgPowerSetPositionals{
      Positional{"profile", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgScreenshotFullscreenPositionals{
      Positional{
          "target",
          "pick, all, or a monitor connector or description; the focused monitor when omitted",
          {},
          false,
          false,
          true
      },
  };
  inline constexpr std::array kMsgSettingsOpenPositionals{
      Positional{"context", {}, {}, false, false, true},
  };
  inline constexpr std::array kMsgSettingsOpenPluginPositionals{
      Positional{"plugin-id", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgSettingsOpenWidgetPositionals{
      Positional{"bar-name", {}, {}, false, false, false},
      Positional{"widget-name", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgSettingsTogglePositionals{
      Positional{"context", {}, {}, false, false, true},
  };
  inline constexpr std::array kMsgTaskbarCyclePositionals{
      Positional{"direction", {}, kMsgDirectionChoices, true, false, false},
  };
  inline constexpr std::array kMsgThemeModeSetPositionals{
      Positional{"mode", {}, kMsgThemeModeSetModeChoices, true, false, false},
  };
  inline constexpr std::array kMsgVolumeDownPositionals{
      Positional{"step", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgVolumeOsdPositionals{
      Positional{"value", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgVolumeSetPositionals{
      Positional{"value", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgVolumeUpPositionals{
      Positional{"step", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgWallpaperGetPositionals{
      Positional{"connector", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgWallpaperNextPositionals{
      Positional{"connector", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgWallpaperPreviousPositionals{
      Positional{"connector", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgWallpaperRandomPositionals{
      Positional{"connector", {}, {}, false, false, false},
  };
  inline constexpr std::array kMsgWallpaperSetPositionals{
      Positional{"connector", {}, {}, false, false, false},
      Positional{"path", {}, {}, true, false, false},
  };
  inline constexpr std::array<std::string_view, 5> kMsgWindowSwitcherChoices{
      "all", "output", "workspace", "current", "reverse"
  };
  inline constexpr std::array kMsgWindowSwitcherPositionals{
      Positional{
          "option", "A scope (all, output, workspace, current) and/or reverse", kMsgWindowSwitcherChoices, false, true,
          false
      },
  };
  inline constexpr std::array kMsgWorkspaceAlertAddPositionals{
      Positional{"workspace", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgWorkspaceAlertAddWindowPositionals{
      Positional{"window-id", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgWorkspaceAlertClearPositionals{
      Positional{"workspace", {}, {}, true, false, false},
  };
  inline constexpr std::array kMsgWorkspaceSwitchPositionals{
      Positional{"direction", {}, kMsgDirectionChoices, true, false, false},
  };
  inline constexpr std::array<std::string_view, 4> kMsgScreenshotFormatChoices{"png", "jpeg", "webp", "jxl"};
  inline constexpr std::array kMsgScreenshotFlags{
      Flag{"--save-to-file", {}, {}, "Set save_to_file = true for this call", {}, {}, false, false},
      Flag{"--no-save-to-file", {}, {}, "Set save_to_file = false for this call", {}, {}, false, false},
      Flag{"--copy-to-clipboard", {}, {}, "Set copy_to_clipboard = true for this call", {}, {}, false, false},
      Flag{"--no-copy-to-clipboard", {}, {}, "Set copy_to_clipboard = false for this call", {}, {}, false, false},
      Flag{"--pipe-to-command", {}, {}, "Set pipe_to_command = true for this call", {}, {}, false, false},
      Flag{"--no-pipe-to-command", {}, {}, "Set pipe_to_command = false for this call", {}, {}, false, false},
      Flag{"--freeze-screen", {}, {}, "Set freeze_screen = true for this call", {}, {}, false, false},
      Flag{"--no-freeze-screen", {}, {}, "Set freeze_screen = false for this call", {}, {}, false, false},
      Flag{"--confirm-region", {}, {}, "Set confirm_region = true for this call", {}, {}, false, false},
      Flag{"--no-confirm-region", {}, {}, "Set confirm_region = false for this call", {}, {}, false, false},
      Flag{"--remember-last-region", {}, {}, "Set remember_last_region = true for this call", {}, {}, false, false},
      Flag{"--no-remember-last-region", {}, {}, "Set remember_last_region = false for this call", {}, {}, false, false},
      Flag{"--show-cursor", {}, {}, "Set show_cursor = true for this call", {}, {}, false, false},
      Flag{"--no-show-cursor", {}, {}, "Set show_cursor = false for this call", {}, {}, false, false},
      Flag{"--annotate", {}, {}, "Set annotate = true for this call", {}, {}, false, false},
      Flag{"--no-annotate", {}, {}, "Set annotate = false for this call", {}, {}, false, false},
      Flag{
          "--skip-annotate-on-copy-save",
          {},
          {},
          "Set skip_annotate_on_copy_save = true for this call",
          {},
          {},
          false,
          false
      },
      Flag{
          "--no-skip-annotate-on-copy-save",
          {},
          {},
          "Set skip_annotate_on_copy_save = false for this call",
          {},
          {},
          false,
          false
      },
      Flag{"--pipe-command", {}, "<command>", "Set pipe_command for this call", {}, {}, false, false},
      Flag{
          "--directory",
          {},
          "<dir>",
          "Set directory for this call; relative paths resolve against the caller's directory",
          {},
          {},
          false,
          false
      },
      Flag{"--filename-pattern", {}, "<pattern>", "Set filename_pattern for this call", {}, {}, false, false},
      Flag{"--append-mode-suffix", {}, {}, "Set append_mode_suffix = true for this call", {}, {}, false, false},
      Flag{"--no-append-mode-suffix", {}, {}, "Set append_mode_suffix = false for this call", {}, {}, false, false},
      Flag{"--format", {}, "<format>", "Set format for this call", kMsgScreenshotFormatChoices, {}, false, false},
      Flag{"--quality", {}, "<1-100>", "Set quality for this call", {}, {}, false, false},
  };

  namespace msg {
    inline constexpr Command annotate{
        "annotate",
        "Draw on the screen over running apps, or annotate an image file; press Z or the Freeze button to capture the "
        "background",
        {},
        {},
        kMsgScreenshotFlags,
        kMsgAnnotatePositionals,
        {},
        false
    };
    inline constexpr Command barAutoHideSet{
        "bar-auto-hide-set", "Set auto-hide state for a bar", {}, {}, {}, kMsgBarAutoHideSetPositionals, {}, false
    };
    inline constexpr Command barHide{"bar-hide", "Hide one or all bars and release their layout gaps",
                                     {},         {},
                                     {},         kMsgBarHidePositionals,
                                     {},         false};
    inline constexpr Command barLayerSet{
        "bar-layer-set", "Set one or all bar layers", {}, {}, {}, kMsgBarLayerSetPositionals, {}, false
    };
    inline constexpr Command barReserveToggle{
        "bar-reserve-toggle",
        "Temporarily toggle reserve space for one or all bars",
        {},
        {},
        {},
        kMsgBarReserveTogglePositionals,
        {},
        false
    };
    inline constexpr Command barShow{"bar-show", "Show one or all bars", {}, {}, {}, kMsgBarShowPositionals, {}, false};
    inline constexpr Command barToggle{
        "bar-toggle", "Toggle visibility for one or all bars", {}, {}, {}, kMsgBarTogglePositionals, {}, false
    };
    inline constexpr Command bluetoothDisable{"bluetooth-disable", "Disable Bluetooth", {}, {}, {}, {}, {}, false};
    inline constexpr Command bluetoothEnable{"bluetooth-enable", "Enable Bluetooth", {}, {}, {}, {}, {}, false};
    inline constexpr Command bluetoothGet{"bluetooth-get", "Print Bluetooth state", {}, {}, {}, {}, {}, false};
    inline constexpr Command bluetoothToggle{"bluetooth-toggle", "Toggle Bluetooth", {}, {}, {}, {}, {}, false};
    inline constexpr Command brightnessDown{
        "brightness-down",
        "Decrease brightness (defaults to current monitor)",
        {},
        {},
        {},
        kMsgBrightnessDownPositionals,
        {},
        false
    };
    inline constexpr Command brightnessListBacklightDevices{
        "brightness-list-backlight-devices", "List available sysfs backlight device names", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command brightnessOsd{
        "brightness-osd",
        "Show brightness OSD without changing brightness",
        {},
        {},
        {},
        kMsgBrightnessOsdPositionals,
        {},
        false
    };
    inline constexpr Command brightnessSet{"brightness-set",
                                           "Set brightness (defaults to current monitor)",
                                           {},
                                           {},
                                           {},
                                           kMsgBrightnessSetPositionals,
                                           {},
                                           false};
    inline constexpr Command brightnessUp{
        "brightness-up",
        "Increase brightness (defaults to current monitor)",
        {},
        {},
        {},
        kMsgBrightnessUpPositionals,
        {},
        false
    };
    inline constexpr Command caffeineDisable{
        "caffeine-disable", "Disable caffeine (idle inhibitor)", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command caffeineEnable{
        "caffeine-enable", "Enable caffeine (idle inhibitor)", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command caffeineToggle{
        "caffeine-toggle", "Toggle caffeine (idle inhibitor)", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command clipboardClear{"clipboard-clear", "Clear clipboard history", {}, {}, {}, {}, {}, false};
    inline constexpr Command clipboardCopy{
        "clipboard-copy", "Copy text to the clipboard", {}, {}, {}, kMsgClipboardCopyPositionals, {}, false
    };
    inline constexpr Command clipboardGet{
        "clipboard-get",
        "Print the most recent clipboard text (empty when the selection holds no text)",
        {},
        {},
        {},
        {},
        {},
        false
    };
    inline constexpr Command colorPick{
        "color-pick", "Pick a color from the screen and copy its hex value", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command colorSchemeGet{
        "color-scheme-get", "Print the active color scheme source and name as JSON", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command colorSchemeSet{"color-scheme-set",
                                            "Save the palette source and selection",
                                            {},
                                            {},
                                            {},
                                            {},
                                            kMsgColorSchemeSetSubcommands,
                                            false};
    inline constexpr Command configGet{"config-get", "Get a config value",     {}, {},
                                       {},           kMsgConfigGetPositionals, {}, false};
    inline constexpr Command configSet{
        "config-set", "Save a persistent config override", {}, {}, {}, kMsgConfigSetPositionals, {}, false
    };
    inline constexpr Command configReload{
        pollen::desktop::ipc::cmd::configReload, "Reload the config file", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command desktopWidgetsEditOpen{
        "desktop-widgets-edit-open", "Open the desktop widgets editor", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command desktopWidgetsEditClose{
        "desktop-widgets-edit-close", "Close the desktop widgets editor", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command desktopWidgetsEditToggle{
        "desktop-widgets-edit-toggle", "Toggle the desktop widgets editor", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command desktopWidgetsHide{
        "desktop-widgets-hide",
        "Hide desktop widgets now (runtime only; does not change the saved setting)",
        {},
        {},
        {},
        {},
        {},
        false
    };
    inline constexpr Command desktopWidgetsShow{
        "desktop-widgets-show",
        "Show desktop widgets now (runtime only; does not change the saved setting)",
        {},
        {},
        {},
        {},
        {},
        false
    };
    inline constexpr Command desktopWidgetsToggle{
        "desktop-widgets-toggle",
        "Toggle desktop widgets visibility (runtime only; does not change the saved setting)",
        {},
        {},
        {},
        {},
        {},
        false
    };
    inline constexpr std::array kMsgDmenuFlags{
        Flag{"--prompt", "-p", "<text>", "Set the launcher prompt", {}, {}, false, false},
    };
    // Handled by pollen-msg itself over the dedicated dmenu socket, not the main IPC.
    inline constexpr Command dmenu{
        "dmenu",
        "Pick a line from stdin in the launcher",
        "Reads newline-separated items from stdin, shows them in the launcher,\n"
        "and prints the picked line to stdout. Exits 1 when cancelled.\n\n"
        "Example:\n"
        "  printf 'Lock\\nLogout\\nReboot' | pollen-msg dmenu -p Session",
        {},
        kMsgDmenuFlags,
        {},
        {},
        false,
    };
    inline constexpr Command dockHide{"dock-hide", "Hide the dock (persists override)", {}, {}, {}, {}, {}, false};
    inline constexpr Command dockReload{"dock-reload", "Reload dock configuration", {}, {}, {}, {}, {}, false};
    inline constexpr Command dockShow{"dock-show", "Show the dock (persists override)", {}, {}, {}, {}, {}, false};
    inline constexpr Command dockToggle{"dock-toggle", "Toggle dock visibility (persists override)", {}, {}, {}, {}, {},
                                        false};
    inline constexpr Command dpmsOff{"dpms-off", "Turn monitors off", {}, {}, {}, {}, {}, false};
    inline constexpr Command dpmsOn{"dpms-on", "Turn monitors on", {}, {}, {}, {}, {}, false};
    inline constexpr Command effectsProfileSet{
        "effects-profile-set",
        "Set the EasyEffects output or input profile",
        {},
        {},
        {},
        kMsgEffectsProfileSetPositionals,
        {},
        false
    };
    inline constexpr Command keyboardBacklightDown{
        "keyboard-backlight-down", "Decrease all keyboard backlights by 5%", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command keyboardBacklightOsd{
        "keyboard-backlight-osd",
        "Show keyboard backlight OSD without changing brightness",
        {},
        {},
        {},
        kMsgKeyboardBacklightOsdPositionals,
        {},
        false
    };
    inline constexpr Command keyboardBacklightSet{
        "keyboard-backlight-set",
        "Set all keyboard backlights (0-100 percentage)",
        {},
        {},
        {},
        kMsgKeyboardBacklightSetPositionals,
        {},
        false
    };
    inline constexpr Command keyboardBacklightToggle{
        "keyboard-backlight-toggle", "Toggle all keyboard backlights on/off", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command keyboardBacklightUp{
        "keyboard-backlight-up", "Increase all keyboard backlights by 5%", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command keyboardLayoutCycle{
        "keyboard-layout-cycle", "Switch to the next keyboard layout", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command lockscreenWidgetsEditOpen{
        "lockscreen-widgets-edit-open", "Open the lockscreen widgets editor", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command lockscreenWidgetsEditClose{
        "lockscreen-widgets-edit-close", "Close the lockscreen widgets editor", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command lockscreenWidgetsEditToggle{
        "lockscreen-widgets-edit-toggle", "Toggle the lockscreen widgets editor", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command logLevelSet{
        "log-level-set", "Set the console log level", {}, {}, {}, kMsgLogLevelSetPositionals, {}, false
    };
    inline constexpr Command logLevelGet{
        "log-level-get", "Print the current console log level", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command mediaNext{"media-next", "Skip to the next track", {}, {}, {}, {}, {}, false};
    inline constexpr Command mediaNextPlayer{
        "media-next-player", "Make the next media player active", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command mediaPause{"media-pause", "Pause playback", {}, {}, {}, {}, {}, false};
    inline constexpr Command mediaPlay{"media-play", "Resume playback", {}, {}, {}, {}, {}, false};
    inline constexpr Command mediaPrevious{"media-previous", "Go to the previous track", {}, {}, {}, {}, {}, false};
    inline constexpr Command mediaPreviousPlayer{
        "media-previous-player", "Make the previous media player active", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command mediaStop{"media-stop", "Stop playback", {}, {}, {}, {}, {}, false};
    inline constexpr Command mediaToggle{"media-toggle", "Play or pause", {}, {}, {}, {}, {}, false};
    inline constexpr Command mediaVolumeDown{"media-volume-down",
                                             "Decrease the active player's volume",
                                             {},
                                             {},
                                             {},
                                             kMsgMediaVolumeStepPositionals,
                                             {},
                                             false};
    inline constexpr Command mediaVolumeSet{
        "media-volume-set", "Set the active player's volume", {}, {}, {}, kMsgMediaVolumeSetPositionals, {}, false
    };
    inline constexpr Command mediaVolumeUp{"media-volume-up",
                                           "Increase the active player's volume",
                                           {},
                                           {},
                                           {},
                                           kMsgMediaVolumeStepPositionals,
                                           {},
                                           false};
    inline constexpr Command micMuteToggle{"mic-mute-toggle", "Toggle microphone mute", {}, {}, {}, {}, {}, false};
    inline constexpr Command micVolumeDown{
        "mic-volume-down", "Decrease microphone volume", {}, {}, {}, kMsgMicVolumeDownPositionals, {}, false
    };
    inline constexpr Command micVolumeOsd{
        "mic-volume-osd",
        "Show the microphone volume OSD without changing volume (defaults to the current volume)",
        {},
        {},
        {},
        kMsgMicVolumeOsdPositionals,
        {},
        false
    };
    inline constexpr Command micVolumeSet{
        "mic-volume-set", "Set microphone volume", {}, {}, {}, kMsgMicVolumeSetPositionals, {}, false
    };
    inline constexpr Command micVolumeUp{
        "mic-volume-up", "Increase microphone volume", {}, {}, {}, kMsgMicVolumeUpPositionals, {}, false
    };
    inline constexpr Command networkToggle{"network-toggle",
                                           "Disconnect the active network, or reconnect when nothing is connected",
                                           {},
                                           {},
                                           {},
                                           {},
                                           {},
                                           false};
    inline constexpr Command nightlightDisable{
        "nightlight-disable", "Disable night light schedule", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command nightlightEnable{
        "nightlight-enable", "Enable night light schedule", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command nightlightForceToggle{
        "nightlight-force-toggle", "Toggle forced night light mode", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command nightlightTemperatureClear{"nightlight-temperature-clear",
                                                        "Return night light to its scheduled or forced temperature",
                                                        {},
                                                        {},
                                                        {},
                                                        {},
                                                        {},
                                                        false};
    inline constexpr Command nightlightTemperatureSet{
        "nightlight-temperature-set",
        "Override the night light temperature",
        {},
        {},
        {},
        kMsgNightlightTemperatureSetPositionals,
        {},
        false
    };
    inline constexpr Command nightlightToggle{
        "nightlight-toggle", "Toggle night light schedule", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command notificationClearActive{
        "notification-clear-active", "Dismiss all currently active notifications", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command notificationClearHistory{
        "notification-clear-history", "Clear notification history", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command notificationDndSet{
        "notification-dnd-set",
        "Set notification Do Not Disturb state",
        {},
        {},
        {},
        kMsgNotificationDndSetPositionals,
        {},
        false
    };
    inline constexpr Command notificationDndGet{
        "notification-dnd-get", "Print notification Do Not Disturb state", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command notificationDndToggle{
        "notification-dnd-toggle", "Toggle notification Do Not Disturb state", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command notificationInvokeLatest{
        "notification-invoke-latest",
        "Invoke the default action of the most recent active notification",
        {},
        {},
        {},
        {},
        {},
        false
    };
    inline constexpr Command notificationShow{
        "notification-show",
        "Show a desktop notification",
        "Use -- before a summary or body that starts with a dash.",
        {},
        kMsgNotificationShowFlags,
        kMsgNotificationShowPositionals,
        {},
        false
    };
    inline constexpr Command osdDisable{"osd-disable", "Disable OSD popups", {}, {}, {}, {}, {}, false};
    inline constexpr Command osdEnable{"osd-enable", "Enable OSD popups", {}, {}, {}, {}, {}, false};
    inline constexpr Command osdShow{"osd-show", "Show a custom OSD popup", {}, {},
                                     {},         kMsgOsdShowPositionals,    {}, false};
    inline constexpr Command osdToggle{"osd-toggle", "Toggle OSD popups", {}, {}, {}, {}, {}, false};
    inline constexpr Command panelClose{
        "panel-close",
        "Close the active panel, or close the named panel if it is active",
        {},
        {},
        {},
        kMsgPanelClosePositionals,
        {},
        false
    };
    inline constexpr Command panelOpen{
        "panel-open", "Open a panel by id, optionally with context (e.g. launcher /emo, control-center audio)",
        {},           {},
        {},           kMsgPanelOpenPositionals,
        {},           false
    };
    inline constexpr Command panelToggle{
        "panel-toggle",
        "Toggle a panel by id, optionally with context (e.g. launcher /emo, control-center audio)",
        {},
        {},
        {},
        kMsgPanelTogglePositionals,
        {},
        false
    };
    inline constexpr Command pluginDisable{
        "plugin-disable", "Disable a plugin", {}, {}, {}, kMsgPluginDisablePositionals, {}, false
    };
    inline constexpr Command pluginDispatch{
        "plugin-dispatch", "Dispatch an event to a plugin entry", {}, {}, {}, kMsgPluginDispatchPositionals, {}, false
    };
    inline constexpr Command pluginEnable{
        "plugin-enable", "Enable a plugin", {}, {}, {}, kMsgPluginEnablePositionals, {}, false
    };
    inline constexpr Command pluginList{"plugin-list", "List installed plugins", {}, {}, {}, {}, {}, false};
    inline constexpr Command pluginSourceAdd{
        "plugin-source-add", "Add a plugin source", {}, {}, {}, kMsgPluginSourceAddPositionals, {}, false
    };
    inline constexpr Command pluginSourceList{"plugin-source-list", "List plugin sources", {}, {}, {}, {}, {}, false};
    inline constexpr Command pluginSourceRemove{
        "plugin-source-remove", "Remove a plugin source", {}, {}, {}, kMsgPluginSourceRemovePositionals, {}, false
    };
    inline constexpr Command pluginSourceUpdate{"plugin-source-update",
                                                "Update the plugins from a source",
                                                {},
                                                {},
                                                {},
                                                kMsgPluginSourceUpdatePositionals,
                                                {},
                                                false};
    inline constexpr Command powerCycle{
        "power-cycle",
        "Step through UPower's ordered profile list, forward by default (wraps)",
        {},
        {},
        {},
        kMsgPowerCyclePositionals,
        {},
        false
    };
    inline constexpr Command powerSet{
        "power-set", "Set the UPower power profile (e.g. performance, balanced, power-saver)",
        {},          {},
        {},          kMsgPowerSetPositionals,
        {},          false
    };
    inline constexpr Command screenshotAnnotate{
        "screenshot-annotate",
        "Freeze the screen and annotate it, then copy or save",
        {},
        {},
        kMsgScreenshotFlags,
        {},
        {},
        false
    };
    inline constexpr Command screenshotFullscreen{
        "screenshot-fullscreen",
        "Capture the focused monitor by default, pick interactively with pick, or all outputs with all",
        {},
        {},
        kMsgScreenshotFlags,
        kMsgScreenshotFullscreenPositionals,
        {},
        false
    };
    inline constexpr Command screenshotRegion{
        "screenshot-region", "Start an interactive region screenshot", {}, {}, kMsgScreenshotFlags, {}, {}, false
    };
    inline constexpr Command screenshotWindow{
        "screenshot-window", "Capture the focused window", {}, {}, kMsgScreenshotFlags, {}, {}, false
    };
    inline constexpr Command sessionLock{"session-lock", "Lock the session", {}, {}, {}, {}, {}, false};
    inline constexpr Command sessionReboot{"session-reboot", "Reboot the computer", {}, {}, {}, {}, {}, false};
    inline constexpr Command sessionShutdown{"session-shutdown", "Shut down the computer", {}, {}, {}, {}, {}, false};
    inline constexpr Command sessionSuspend{"session-suspend", "Suspend the computer", {}, {}, {}, {}, {}, false};
    inline constexpr Command settingsClose{"settings-close", "Close the settings window", {}, {}, {}, {}, {}, false};
    inline constexpr Command settingsOpen{
        "settings-open",
        "Open the settings window, or focus it if already open, optionally at a specific section",
        {},
        {},
        {},
        kMsgSettingsOpenPositionals,
        {},
        false
    };
    inline constexpr Command settingsOpenPlugin{
        "settings-open-plugin",
        "Open the settings window at a plugin's settings (e.g. noctalia/notes)",
        {},
        {},
        {},
        kMsgSettingsOpenPluginPositionals,
        {},
        false
    };
    inline constexpr Command settingsOpenWidget{
        "settings-open-widget",
        "Open the settings window at a bar widget; from a widget gesture, targets that widget",
        {},
        {},
        {},
        kMsgSettingsOpenWidgetPositionals,
        {},
        false
    };
    inline constexpr Command settingsToggle{
        "settings-toggle",
        "Toggle the settings window, optionally at a specific section",
        {},
        {},
        {},
        kMsgSettingsTogglePositionals,
        {},
        false
    };
    inline constexpr Command status{"status", "Print current state as JSON", {}, {}, {}, {}, {}, false};
    inline constexpr Command taskbarCycle{
        "taskbar-cycle",
        "Step to the adjacent task or workspace group in the invoking taskbar",
        {},
        {},
        {},
        kMsgTaskbarCyclePositionals,
        {},
        false
    };
    inline constexpr Command templatesApply{
        "templates-apply", "Apply configured theme templates for the current palette", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command themeModeGet{
        "theme-mode-get", "Print the current resolved theme mode", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command themeModeSet{
        "theme-mode-set", "Save the theme mode", {}, {}, {}, kMsgThemeModeSetPositionals, {}, false
    };
    inline constexpr Command themeModeToggle{
        "theme-mode-toggle", "Toggle theme mode between dark and light", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command volumeDown{
        "volume-down", "Decrease speaker volume", {}, {}, {}, kMsgVolumeDownPositionals, {}, false
    };
    inline constexpr Command volumeMuteToggle{"volume-mute-toggle", "Toggle speaker mute", {}, {}, {}, {}, {}, false};
    inline constexpr Command volumeOsd{
        "volume-osd", "Show the volume OSD without changing volume (defaults to the current volume)",
        {},           {},
        {},           kMsgVolumeOsdPositionals,
        {},           false
    };
    inline constexpr Command volumeSet{"volume-set", "Set speaker volume",     {}, {},
                                       {},           kMsgVolumeSetPositionals, {}, false};
    inline constexpr Command volumeUp{"volume-up", "Increase speaker volume", {}, {},
                                      {},          kMsgVolumeUpPositionals,   {}, false};
    inline constexpr Command wallpaperGet{
        "wallpaper-get",
        "Print default wallpaper path, or effective path for an output",
        {},
        {},
        {},
        kMsgWallpaperGetPositionals,
        {},
        false
    };
    inline constexpr Command wallpaperNext{"wallpaper-next",
                                           "Switch to the next wallpaper immediately",
                                           {},
                                           {},
                                           {},
                                           kMsgWallpaperNextPositionals,
                                           {},
                                           false};
    inline constexpr Command wallpaperPrevious{
        "wallpaper-previous",
        "Switch to the previous wallpaper immediately",
        {},
        {},
        {},
        kMsgWallpaperPreviousPositionals,
        {},
        false
    };
    inline constexpr Command wallpaperRandom{"wallpaper-random",
                                             "Switch to a random wallpaper immediately",
                                             {},
                                             {},
                                             {},
                                             kMsgWallpaperRandomPositionals,
                                             {},
                                             false};
    inline constexpr Command wallpaperSet{
        "wallpaper-set",
        "Set wallpaper for all or a specific output (persisted)",
        {},
        {},
        {},
        kMsgWallpaperSetPositionals,
        {},
        false
    };
    inline constexpr Command wifiDisable{"wifi-disable", "Disable Wi-Fi", {}, {}, {}, {}, {}, false};
    inline constexpr Command wifiEnable{"wifi-enable", "Enable Wi-Fi", {}, {}, {}, {}, {}, false};
    inline constexpr Command wifiGet{"wifi-get", "Print Wi-Fi state", {}, {}, {}, {}, {}, false};
    inline constexpr Command wifiToggle{"wifi-toggle", "Toggle Wi-Fi", {}, {}, {}, {}, {}, false};
    inline constexpr Command windowSwitcherClose{
        "window-switcher-close", "Close the window switcher", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command windowSwitcherCycle{
        "window-switcher-cycle",
        "Open the window switcher, or step to the next window when it is open",
        {},
        {},
        {},
        kMsgWindowSwitcherPositionals,
        {},
        false
    };
    inline constexpr Command windowSwitcherHold{
        "window-switcher-hold",
        "Like window-switcher-cycle, but pick the window when the held modifier is released",
        {},
        {},
        {},
        kMsgWindowSwitcherPositionals,
        {},
        false
    };
    inline constexpr Command workspaceAlertAdd{
        "workspace-alert-add",
        "Add a workspace alert (by number, name, or id)",
        {},
        {},
        {},
        kMsgWorkspaceAlertAddPositionals,
        {},
        false
    };
    inline constexpr Command workspaceAlertAddWindow{
        "workspace-alert-add-window",
        "Add a workspace alert for a window",
        {},
        {},
        {},
        kMsgWorkspaceAlertAddWindowPositionals,
        {},
        false
    };
    inline constexpr Command workspaceAlertClear{
        "workspace-alert-clear", "Clear a workspace alert", {}, {}, {}, kMsgWorkspaceAlertClearPositionals, {}, false
    };
    inline constexpr Command workspaceAlertClearAll{
        "workspace-alert-clear-all", "Clear all workspace alerts", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command workspaceAlertList{
        "workspace-alert-list", "Print workspace alerts", {}, {}, {}, {}, {}, false
    };
    inline constexpr Command workspaceSwitch{
        "workspace-switch",
        "Switch to the adjacent workspace on the target monitor (stops at both ends)",
        {},
        {},
        {},
        kMsgWorkspaceSwitchPositionals,
        {},
        false
    };
  } // namespace msg

  inline constexpr std::array kMsgSubcommands{
      msg::annotate,
      msg::barAutoHideSet,
      msg::barHide,
      msg::barLayerSet,
      msg::barReserveToggle,
      msg::barShow,
      msg::barToggle,
      msg::bluetoothDisable,
      msg::bluetoothEnable,
      msg::bluetoothGet,
      msg::bluetoothToggle,
      msg::brightnessDown,
      msg::brightnessListBacklightDevices,
      msg::brightnessOsd,
      msg::brightnessSet,
      msg::brightnessUp,
      msg::caffeineDisable,
      msg::caffeineEnable,
      msg::caffeineToggle,
      msg::clipboardClear,
      msg::clipboardCopy,
      msg::clipboardGet,
      msg::colorPick,
      msg::colorSchemeGet,
      msg::colorSchemeSet,
      msg::configGet,
      msg::configSet,
      msg::configReload,
      msg::desktopWidgetsEditClose,
      msg::desktopWidgetsEditOpen,
      msg::desktopWidgetsEditToggle,
      msg::desktopWidgetsHide,
      msg::desktopWidgetsShow,
      msg::desktopWidgetsToggle,
      msg::dmenu,
      msg::dockHide,
      msg::dockReload,
      msg::dockShow,
      msg::dockToggle,
      msg::dpmsOff,
      msg::dpmsOn,
      msg::effectsProfileSet,
      msg::keyboardBacklightDown,
      msg::keyboardBacklightOsd,
      msg::keyboardBacklightSet,
      msg::keyboardBacklightToggle,
      msg::keyboardBacklightUp,
      msg::keyboardLayoutCycle,
      msg::lockscreenWidgetsEditClose,
      msg::lockscreenWidgetsEditOpen,
      msg::lockscreenWidgetsEditToggle,
      msg::logLevelGet,
      msg::logLevelSet,
      msg::mediaNext,
      msg::mediaNextPlayer,
      msg::mediaPause,
      msg::mediaPlay,
      msg::mediaPrevious,
      msg::mediaPreviousPlayer,
      msg::mediaStop,
      msg::mediaToggle,
      msg::mediaVolumeDown,
      msg::mediaVolumeSet,
      msg::mediaVolumeUp,
      msg::micMuteToggle,
      msg::micVolumeDown,
      msg::micVolumeOsd,
      msg::micVolumeSet,
      msg::micVolumeUp,
      msg::networkToggle,
      msg::nightlightDisable,
      msg::nightlightEnable,
      msg::nightlightForceToggle,
      msg::nightlightTemperatureClear,
      msg::nightlightTemperatureSet,
      msg::nightlightToggle,
      msg::notificationClearActive,
      msg::notificationClearHistory,
      msg::notificationDndGet,
      msg::notificationDndSet,
      msg::notificationDndToggle,
      msg::notificationInvokeLatest,
      msg::notificationShow,
      msg::osdDisable,
      msg::osdEnable,
      msg::osdShow,
      msg::osdToggle,
      msg::panelClose,
      msg::panelOpen,
      msg::panelToggle,
      msg::pluginDisable,
      msg::pluginDispatch,
      msg::pluginEnable,
      msg::pluginList,
      msg::pluginSourceAdd,
      msg::pluginSourceList,
      msg::pluginSourceRemove,
      msg::pluginSourceUpdate,
      msg::powerCycle,
      msg::powerSet,
      msg::screenshotAnnotate,
      msg::screenshotFullscreen,
      msg::screenshotRegion,
      msg::screenshotWindow,
      msg::sessionLock,
      msg::sessionReboot,
      msg::sessionShutdown,
      msg::sessionSuspend,
      msg::settingsClose,
      msg::settingsOpen,
      msg::settingsOpenPlugin,
      msg::settingsOpenWidget,
      msg::settingsToggle,
      msg::status,
      msg::taskbarCycle,
      msg::templatesApply,
      msg::themeModeGet,
      msg::themeModeSet,
      msg::themeModeToggle,
      msg::volumeDown,
      msg::volumeMuteToggle,
      msg::volumeOsd,
      msg::volumeSet,
      msg::volumeUp,
      msg::wallpaperGet,
      msg::wallpaperNext,
      msg::wallpaperPrevious,
      msg::wallpaperRandom,
      msg::wallpaperSet,
      msg::wifiDisable,
      msg::wifiEnable,
      msg::wifiGet,
      msg::wifiToggle,
      msg::windowSwitcherClose,
      msg::windowSwitcherCycle,
      msg::windowSwitcherHold,
      msg::workspaceAlertAdd,
      msg::workspaceAlertAddWindow,
      msg::workspaceAlertClear,
      msg::workspaceAlertClearAll,
      msg::workspaceAlertList,
      msg::workspaceSwitch,
  };

  inline constexpr Command kMsgCmd{
      "msg", "Send a command to the running instance", {}, {}, {}, {}, kMsgSubcommands, false,
  };

  static_assert(validateCommand(kMsgCmd));

  constexpr const Command* findMsgCommand(std::string_view name) {
    for (const Command& command : kMsgCmd.subcommands) {
      if (command.name == name) {
        return &command;
      }
    }
    return nullptr;
  }

} // namespace pollen::desktop::cli
