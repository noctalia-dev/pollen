#include "config/config_types.h"
#include "config/schema/config_schema.h"
#include "config/schema/config_schema_fields.h"
#include "config/schema/diagnostics.h"
#include "config/schema/engine.h"
#include "config/schema/ranges.h"
#include "core/input/key_chord.h"
#include "pollen-desktop-ipc/config_keys.h"
#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/window_controls.h"

#include <optional>
#include <string>
#include <string_view>

namespace pollen::desktop::config::schema {

  namespace {
    // Plain string, but emitted only when non-empty (shell.lang).
    template <typename Struct> Field<Struct> stringIfNonEmptyField(std::string Struct::* member, std::string_view key) {
      return custom<Struct>(
          key,
          [member, key](const toml::table& tbl, Struct& out, std::string_view parentPath, Diagnostics& diag) {
            if (auto v = tbl[key].value<std::string>()) {
              out.*member = *v;
            } else {
              warnWrongType(tbl, key, parentPath, diag, "a string");
            }
          },
          [member, key](toml::table& tbl, const Struct& in) {
            if (!(in.*member).empty()) {
              tbl.insert_or_assign(key, in.*member);
            }
          }
      );
    }

    const Schema<ShellConfig::AnimationConfig>& shellAnimationSchema() {
      static const Schema<ShellConfig::AnimationConfig> s = {
          field(&ShellConfig::AnimationConfig::enabled, "enabled"),
          field(&ShellConfig::AnimationConfig::speed, "speed", kAnimationSpeedRange),
      };
      return s;
    }

    // Optional strings stored trimmed-or-nullopt, always emitted (value_or("")).
    Field<LauncherListConfig>
    listOptionalString(std::optional<std::string> LauncherListConfig::* member, std::string_view key) {
      return custom<LauncherListConfig>(
          key,
          [member,
           key](const toml::table& tbl, LauncherListConfig& out, std::string_view parentPath, Diagnostics& diag) {
            if (auto v = tbl[key].value<std::string>()) {
              const std::string trimmed = StringUtils::trim(*v);
              out.*member = trimmed.empty() ? std::optional<std::string>{} : std::optional<std::string>{trimmed};
            } else {
              warnWrongType(tbl, key, parentPath, diag, "a string");
            }
          },
          [member, key](toml::table& tbl, const LauncherListConfig& in) {
            tbl.insert_or_assign(key, (in.*member).value_or(""));
          }
      );
    }

    const Schema<LauncherListConfig>& launcherListSchema() {
      static const Schema<LauncherListConfig> s = {
          listOptionalString(&LauncherListConfig::name, "name"),
          listOptionalString(&LauncherListConfig::trigger, "trigger"),
          listOptionalString(&LauncherListConfig::glyph, "glyph"),
          field(&LauncherListConfig::items, "items"),
          listOptionalString(&LauncherListConfig::onPick, "on_pick"),
          field(&LauncherListConfig::allowTyped, "allow_typed"),
          field(&LauncherListConfig::showInSearch, "show_in_search"),
      };
      return s;
    }

    const Schema<ShellConfig::PanelConfig>& shellPanelSchema() {
      static const Schema<ShellConfig::PanelConfig> s = {
          field(&ShellConfig::PanelConfig::backgroundOpacity, "background_opacity", kUnitRange),
          field(&ShellConfig::PanelConfig::borders, "borders"),
          colorField(&ShellConfig::PanelConfig::borderColor, "border_color"),
          field(&ShellConfig::PanelConfig::borderWidth, "border_width", kShellBorderWidthRange),
          field(&ShellConfig::PanelConfig::shadow, "shadow"),
          field(&ShellConfig::PanelConfig::listItemBackground, "list_item_background"),
          enumField(&ShellConfig::PanelConfig::launcherPlacement, "launcher_placement", kPanelPlacements),
          enumField(&ShellConfig::PanelConfig::clipboardPlacement, "clipboard_placement", kPanelPlacements),
          enumField(&ShellConfig::PanelConfig::controlCenterPlacement, "control_center_placement", kPanelPlacements),
          enumField(&ShellConfig::PanelConfig::wallpaperPlacement, "wallpaper_placement", kPanelPlacements),
          enumField(&ShellConfig::PanelConfig::sessionPlacement, "session_placement", kPanelPlacements),
          enumField(
              &ShellConfig::PanelConfig::workspaceLayoutPlacement, "workspace_layout_placement", kPanelPlacements
          ),
          keywordField(&ShellConfig::PanelConfig::launcherPosition, "launcher_position", kPanelPositions),
          keywordField(&ShellConfig::PanelConfig::clipboardPosition, "clipboard_position", kPanelPositions),
          keywordField(&ShellConfig::PanelConfig::controlCenterPosition, "control_center_position", kPanelPositions),
          keywordField(&ShellConfig::PanelConfig::wallpaperPosition, "wallpaper_position", kPanelPositions),
          keywordField(&ShellConfig::PanelConfig::sessionPosition, "session_position", kPanelPositions),
          keywordField(
              &ShellConfig::PanelConfig::workspaceLayoutPosition, "workspace_layout_position", kPanelPositions
          ),
          field(&ShellConfig::PanelConfig::floatingOffset, "floating_offset", Range<std::int64_t>{0, 100}),
          field(&ShellConfig::PanelConfig::openNearClickControlCenter, "open_near_click_control_center"),
          field(&ShellConfig::PanelConfig::openNearClickLauncher, "open_near_click_launcher"),
          field(&ShellConfig::PanelConfig::openNearClickClipboard, "open_near_click_clipboard"),
          field(&ShellConfig::PanelConfig::openNearClickWallpaper, "open_near_click_wallpaper"),
          field(&ShellConfig::PanelConfig::openNearClickSession, "open_near_click_session"),
          field(&ShellConfig::PanelConfig::openNearClickWorkspaceLayout, "open_near_click_workspace_layout"),
      };
      return s;
    }

    const Schema<LauncherProviderConfig>& launcherProviderSchema() {
      static const Schema<LauncherProviderConfig> s = {
          field(&LauncherProviderConfig::prefix, "prefix"),
          optionalBoolField(&LauncherProviderConfig::global, "global"),
      };
      return s;
    }

    const Schema<ShellConfig::LauncherConfig::PanelsConfig>& shellLauncherPanelsSchema() {
      static const Schema<ShellConfig::LauncherConfig::PanelsConfig> s = {
          field(&ShellConfig::LauncherConfig::PanelsConfig::ignored, "ignored"),
      };
      return s;
    }

    const Schema<ShellConfig::LauncherConfig>& shellLauncherSchema() {
      static const Schema<ShellConfig::LauncherConfig> s = {
          enumField(&ShellConfig::LauncherConfig::layout, "layout", ipc::kLauncherLayouts),
          field(&ShellConfig::LauncherConfig::width, "width", pollen::desktop::config::schema::kLauncherWidthRange),
          enumField(
              &ShellConfig::LauncherConfig::searchPosition, "search_position", ShellConfig::kLauncherSearchPositions
          ),
          enumField(&ShellConfig::LauncherConfig::defaultView, "default_view", ipc::kLauncherDefaultViews),
          field(&ShellConfig::LauncherConfig::categories, "categories"),
          field(&ShellConfig::LauncherConfig::categoryIconsOnly, "category_icons_only"),
          field(&ShellConfig::LauncherConfig::showNavigationLabels, "show_navigation_labels"),
          field(&ShellConfig::LauncherConfig::showSettingsButton, "show_settings_button"),
          field(&ShellConfig::LauncherConfig::showSessionButton, "show_session_button"),
          field(&ShellConfig::LauncherConfig::showIcons, "show_icons"),
          field(&ShellConfig::LauncherConfig::colorizeIcons, "colorize_icons"),
          field(&ShellConfig::LauncherConfig::showAppOriginIndicator, "show_app_origin_indicator"),
          field(&ShellConfig::LauncherConfig::compact, "compact"),
          field(&ShellConfig::LauncherConfig::appGrid, "app_grid"),
          field(&ShellConfig::LauncherConfig::showAppActions, "show_app_actions"),
          field(&ShellConfig::LauncherConfig::sortByUsage, "sort_by_usage"),
          field(&ShellConfig::LauncherConfig::ignoreMouse, "ignore_mouse"),
          field(&ShellConfig::LauncherConfig::pinned, "pinned"),
          field(&ShellConfig::LauncherConfig::fetchExchangeRates, "fetch_exchange_rates"),
          field(&ShellConfig::LauncherConfig::providerPrefix, "provider_prefix"),
          enumField(&ShellConfig::LauncherConfig::autoPaste, "auto_paste", kClipboardAutoPasteModes),
          namedMap<ShellConfig::LauncherConfig, LauncherListConfig>(
              &ShellConfig::LauncherConfig::lists, "lists", launcherListSchema(),
              [](LauncherListConfig& e, std::string_view name) { e.id = std::string(name); },
              [](const LauncherListConfig& e) { return e.id; }
          ),
          subTable(&ShellConfig::LauncherConfig::panels, "panels", shellLauncherPanelsSchema()),
          namedMap<ShellConfig::LauncherConfig, LauncherProviderConfig>(
              &ShellConfig::LauncherConfig::providers, "providers", launcherProviderSchema(),
              [](LauncherProviderConfig& elem, std::string_view name) { elem.name = StringUtils::toLower(name); },
              [](const LauncherProviderConfig& elem) { return elem.name; }
          ),
      };
      return s;
    }

    const Schema<ShellConfig::KeyboardLayoutConfig>& shellKeyboardLayoutSchema() {
      static const Schema<ShellConfig::KeyboardLayoutConfig> s = {
          field(&ShellConfig::KeyboardLayoutConfig::customLabels, "custom_labels"),
      };
      return s;
    }

    const Schema<ShellConfig::FontConfig>& shellFontSchema() {
      using Font = ShellConfig::FontConfig;
      static const Schema<Font> s = {
          trimmedStringField(&Font::family, ipc::fonts::family),
          trimmedStringField(&Font::monospace, ipc::fonts::monospace),
          field(&Font::size, ipc::fonts::size, kFontSizeRange),
      };
      return s;
    }

    const Schema<ShellConfig::MaterialConfig>& shellMaterialSchema() {
      using Material = ShellConfig::MaterialConfig;
      static const Schema<Material> s = {
          field(&Material::backgroundOpacity, "background_opacity", kUnitRange),
          field(&Material::compositorBlur, "compositor_blur"),
          field(&Material::shadow, "shadow"),
          colorField(&Material::outline, "outline"),
          field(&Material::outlineWidth, "outline_width", kShellBorderWidthRange),
      };
      return s;
    }

    const Schema<ShellConfig::ScreenFrameConfig>& shellScreenFrameSchema() {
      using Frame = ShellConfig::ScreenFrameConfig;
      using Monitor = ShellConfig::ScreenFrameMonitorOverride;
      static const Schema<Monitor> monitor = {
          field(&Monitor::match, "match"),
          optionalIntField(&Monitor::thickness, "thickness", kScreenFrameThicknessRange),
      };
      static const Schema<Frame> s = {
          field(&Frame::thickness, "thickness", kScreenFrameThicknessRange),
          field(&Frame::radius, "radius", kShellRadiusRange),
          namedMap<Frame, Monitor>(
              &Frame::monitorOverrides, "monitor", monitor, [](Monitor& o, std::string_view name) { o.match = name; },
              [](const Monitor& o) { return o.match; }
          ),
      };
      return s;
    }

    const Schema<ShellConfig::ScreenCornersConfig>& shellScreenCornersSchema() {
      static const Schema<ShellConfig::ScreenCornersConfig> s = {
          field(&ShellConfig::ScreenCornersConfig::enabled, "enabled"),
          field(&ShellConfig::ScreenCornersConfig::size, "size", kScreenCornersSizeRange),
      };
      return s;
    }

    const Schema<ShellConfig::MprisConfig>& shellMprisSchema() {
      static const Schema<ShellConfig::MprisConfig> s = {
          field(&ShellConfig::MprisConfig::blacklist, "blacklist"),
      };
      return s;
    }

    // NOTE: the serializer previously never emitted [shell.screenshot] (read-only gap);
    // including it here fixes the export, mirroring the calendar gap-fix.
    const Schema<ShellConfig::ScreenshotConfig>& shellScreenshotSchema() {
      static const Schema<ShellConfig::ScreenshotConfig> s = {
          field(&ShellConfig::ScreenshotConfig::saveToFile, "save_to_file"),
          field(&ShellConfig::ScreenshotConfig::copyToClipboard, "copy_to_clipboard"),
          field(&ShellConfig::ScreenshotConfig::deleteClearsClipboard, "delete_clears_clipboard"),
          field(&ShellConfig::ScreenshotConfig::freezeScreen, "freeze_screen"),
          field(&ShellConfig::ScreenshotConfig::confirmRegion, "confirm_region"),
          field(&ShellConfig::ScreenshotConfig::rememberLastRegion, "remember_last_region"),
          enumField(&ShellConfig::ScreenshotConfig::regionModifier, "region_modifier", ipc::kScreenshotRegionModifiers),
          field(
              &ShellConfig::ScreenshotConfig::regionBorderWidth, "region_border_width",
              kScreenshotRegionBorderWidthRange
          ),
          field(&ShellConfig::ScreenshotConfig::regionDimOpacity, "region_dim_opacity", kUnitRange),
          field(&ShellConfig::ScreenshotConfig::showRegionHint, "show_region_hint"),
          field(&ShellConfig::ScreenshotConfig::showRegionDimensions, "show_region_dimensions"),
          field(&ShellConfig::ScreenshotConfig::showCursor, "show_cursor"),
          field(&ShellConfig::ScreenshotConfig::annotate, "annotate"),
          field(&ShellConfig::ScreenshotConfig::skipAnnotateOnCopySave, "skip_annotate_on_copy_save"),
          field(&ShellConfig::ScreenshotConfig::pipeToCommand, "pipe_to_command"),
          field(&ShellConfig::ScreenshotConfig::pipeCommand, "pipe_command"),
          field(&ShellConfig::ScreenshotConfig::directory, "directory"),
          field(&ShellConfig::ScreenshotConfig::filenamePattern, "filename_pattern"),
          field(&ShellConfig::ScreenshotConfig::appendModeSuffix, "append_mode_suffix"),
          enumField(&ShellConfig::ScreenshotConfig::format, "format", kScreenshotFormats),
          field(&ShellConfig::ScreenshotConfig::quality, "quality", kScreenshotQualityRange),
      };
      return s;
    }

    const Schema<RecordingConfig>& recordingSchema() {
      namespace rec = ipc::recording;
      static const Schema<RecordingConfig> s = {
          pathStringField(&RecordingConfig::directory, rec::directory),
          field(&RecordingConfig::filenamePattern, rec::filenamePattern),
          field(&RecordingConfig::replayFilenamePattern, rec::replayFilenamePattern),
          field(&RecordingConfig::copyToClipboard, rec::copyToClipboard),
          enumField(&RecordingConfig::container, rec::container, rec::containers),
          field(
              &RecordingConfig::frameRate, rec::frameRate, Range<std::int64_t>{rec::minFrameRate, rec::maxFrameRate, 1}
          ),
          enumField(&RecordingConfig::frameRateMode, rec::frameRateMode, rec::frameRateModes),
          enumField(&RecordingConfig::encoder, rec::encoder, rec::encoders),
          enumField(&RecordingConfig::videoCodec, rec::videoCodec, rec::videoCodecs),
          enumField(&RecordingConfig::quality, rec::quality, rec::qualities),
          field(&RecordingConfig::showCursor, rec::showCursor),
          field(&RecordingConfig::recordDesktopAudio, rec::recordDesktopAudio),
          field(&RecordingConfig::recordMicrophone, rec::recordMicrophone),
          field(&RecordingConfig::microphoneDevice, rec::microphoneDevice),
          enumField(&RecordingConfig::audioCodec, rec::audioCodec, rec::audioCodecs),
          field(&RecordingConfig::audioBitrate, rec::audioBitrate, Range<std::int64_t>{0, rec::maxAudioBitrate, 1}),
          field(
              &RecordingConfig::replayDuration, rec::replayDuration,
              Range<std::int64_t>{rec::minReplayDuration, rec::maxReplayDuration, 1}
          ),
      };
      return s;
    }

    const Schema<ShellConfig::PrivacyConfig>& shellPrivacySchema() {
      static const Schema<ShellConfig::PrivacyConfig> s = {
          field(&ShellConfig::PrivacyConfig::micFilterRegex, "mic_filter_regex"),
          field(&ShellConfig::PrivacyConfig::camFilterRegex, "cam_filter_regex"),
          field(&ShellConfig::PrivacyConfig::screenFilterRegex, "screen_filter_regex"),
      };
      return s;
    }

    // command/label/glyph are stored trimmed-or-nullopt but always emitted (value_or("")).
    Field<SessionPanelActionConfig>
    sessionOptionalString(std::optional<std::string> SessionPanelActionConfig::* member, std::string_view key) {
      return custom<SessionPanelActionConfig>(
          key,
          [member,
           key](const toml::table& tbl, SessionPanelActionConfig& out, std::string_view parentPath, Diagnostics& diag) {
            if (auto v = tbl[key].value<std::string>()) {
              const std::string trimmed = StringUtils::trim(*v);
              out.*member = trimmed.empty() ? std::optional<std::string>{} : std::optional<std::string>{trimmed};
            } else {
              warnWrongType(tbl, key, parentPath, diag, "a string");
            }
          },
          [member, key](toml::table& tbl, const SessionPanelActionConfig& in) {
            tbl.insert_or_assign(key, (in.*member).value_or(""));
          }
      );
    }

    const Schema<SessionPanelActionConfig>& sessionActionSchema() {
      static const Schema<SessionPanelActionConfig> s = {
          custom<SessionPanelActionConfig>(
              "action",
              [](const toml::table& tbl, SessionPanelActionConfig& out, std::string_view parentPath,
                 Diagnostics& diag) {
                if (auto v = tbl["action"].value<std::string>()) {
                  out.action = StringUtils::toLower(StringUtils::trim(*v));
                } else {
                  warnWrongType(tbl, "action", parentPath, diag, "a string");
                }
              },
              [](toml::table& tbl, const SessionPanelActionConfig& in) { tbl.insert_or_assign("action", in.action); }
          ),
          field(&SessionPanelActionConfig::enabled, "enabled"),
          sessionOptionalString(&SessionPanelActionConfig::command, "command"),
          sessionOptionalString(&SessionPanelActionConfig::label, "label"),
          sessionOptionalString(&SessionPanelActionConfig::glyph, "glyph"),
          enumField(&SessionPanelActionConfig::variant, "variant", kSessionActionButtonVariants),
          custom<SessionPanelActionConfig>(
              "shortcut",
              [](const toml::table& tbl, SessionPanelActionConfig& out, std::string_view parentPath,
                 Diagnostics& diag) {
                if (auto v = tbl["shortcut"].value<std::string>()) {
                  const std::string spec = StringUtils::trim(*v);
                  if (!spec.empty()) {
                    out.shortcut = parseKeyChordSpec(spec);
                  }
                } else {
                  warnWrongType(tbl, "shortcut", parentPath, diag, "a string");
                }
              },
              [](toml::table& tbl, const SessionPanelActionConfig& in) {
                tbl.insert_or_assign(
                    "shortcut", in.shortcut.has_value() ? keyChordToString(*in.shortcut) : std::string{}
                );
              }
          ),
          field(&SessionPanelActionConfig::countdownSeconds, "countdown_seconds"),
      };
      return s;
    }

    const Schema<ShellSessionConfig::ShellSessionPowerConfig>& shellSessionPowerSchema() {
      using Power = ShellSessionConfig::ShellSessionPowerConfig;
      static const Schema<Power> s = {
          optionalTrimmedStringField(&Power::suspend, "suspend"),
          optionalTrimmedStringField(&Power::reboot, "reboot"),
          optionalTrimmedStringField(&Power::shutdown, "shutdown"),
      };
      return s;
    }

    const Schema<ShellSessionConfig>& shellSessionSchema() {
      static const Schema<ShellSessionConfig> s = {
          arrayOf<ShellSessionConfig, SessionPanelActionConfig>(
              &ShellSessionConfig::actions, "actions", sessionActionSchema(),
              [](const SessionPanelActionConfig& a) { return !a.action.empty(); }
          ).constrained({.min = {}, .max = {}, .values = {std::begin(kSessionActions), std::end(kSessionActions)}}),
          field(&ShellSessionConfig::grid, "grid"),
          field(&ShellSessionConfig::gridColumns, "grid_columns", kSessionGridColumnsRange),
          field(&ShellSessionConfig::showShortcuts, "show_shortcuts"),
          subTable(&ShellSessionConfig::power, "power", shellSessionPowerSchema()),
      };
      return s;
    }
  } // namespace

  const Schema<ShellConfig>& shellSchema() {
    static const Schema<ShellConfig> s = {
        field(&ShellConfig::cornerRadiusScale, ipc::appearance::cornerRadiusScale, kCornerRadiusScaleRange),
        field(&ShellConfig::windowControls, ipc::windowControls::key),
        field(&ShellConfig::buttonBorders, ipc::appearance::buttonBorders),
        field(&ShellConfig::inputBorders, "input_borders"),
        field(&ShellConfig::popupBorders, "popup_borders"),
        field(&ShellConfig::popupShadows, "popup_shadows"),
        field(&ShellConfig::cardBorders, "card_borders"),
        subTable(&ShellConfig::font, ipc::configKey::font, shellFontSchema()),
        stringIfNonEmptyField(&ShellConfig::iconTheme, "icon_theme"),
        stringIfNonEmptyField(&ShellConfig::lang, "lang"),
        field(&ShellConfig::timeFormat, "time_format"),
        field(&ShellConfig::dateFormat, "date_format"),
        field(&ShellConfig::offlineMode, "offline_mode"),
        stringIfNonEmptyField(&ShellConfig::panelAnchorBar, "panel_anchor_bar"),
        field(&ShellConfig::externalIpEnabled, "external_ip_enabled"),
        field(&ShellConfig::umbrielOverviewTypeToLaunchEnabled, "umbriel_overview_type_to_launch_enabled"),
        field(&ShellConfig::umbrielAudioProviderEnabled, "umbriel_audio_provider_enabled"),
        enumField(&ShellConfig::passwordMaskStyle, "password_style", kPasswordMaskStyles),
        field(&ShellConfig::readlineShortcuts, "readline_shortcuts"),
        field(&ShellConfig::settingsAlwaysExpanded, "settings_always_expanded"),
        field(&ShellConfig::showLocation, "show_location"),
        enumField(&ShellConfig::appIconSource, "app_icon_source", kAppIconSources),
        colorSpecField(&ShellConfig::appIconColor, "app_icon_color", /*alwaysEmit=*/false),
        field(&ShellConfig::launchAppsAsSystemdServices, "launch_apps_as_systemd_services"),
        field(&ShellConfig::launchAppsCustomCommand, "launch_apps_custom_command"),
        field(&ShellConfig::clipboardEnabled, "clipboard_enabled"),
        field(&ShellConfig::clipboardKeepFromClosedApps, "clipboard_keep_from_closed_apps"),
        field(
            &ShellConfig::clipboardHistoryMaxEntries, "clipboard_history_max_entries", kClipboardHistoryMaxEntriesRange
        ),
        field(&ShellConfig::clipboardConfirmClearHistory, "clipboard_confirm_clear_history"),
        field(&ShellConfig::sharedGlContext, "shared_gl_context"),
        field(&ShellConfig::disableMipmaps, "disable_mipmaps"),
        enumField(&ShellConfig::clipboardAutoPaste, "clipboard_auto_paste", kClipboardAutoPasteModes),
        field(&ShellConfig::clipboardImageActionCommand, "clipboard_image_action_command"),
        pathStringField(&ShellConfig::avatarPath, "avatar_path"),
        subTable(&ShellConfig::animation, "animation", shellAnimationSchema()),
        subTable(&ShellConfig::panel, "panel", shellPanelSchema()),
        subTable(&ShellConfig::launcher, "launcher", shellLauncherSchema()),
        subTable(&ShellConfig::keyboardLayout, "keyboard_layout", shellKeyboardLayoutSchema()),
        subTable(&ShellConfig::material, "material", shellMaterialSchema()),
        subTable(&ShellConfig::screenFrame, "screen_frame", shellScreenFrameSchema()),
        subTable(&ShellConfig::screenCorners, "screen_corners", shellScreenCornersSchema()),
        subTable(&ShellConfig::mpris, "mpris", shellMprisSchema()),
        subTable(&ShellConfig::screenshot, "screenshot", shellScreenshotSchema()),
        subTable(&ShellConfig::recording, ipc::recording::section, recordingSchema()),
        subTable(&ShellConfig::privacy, "privacy", shellPrivacySchema()),
        subTable(&ShellConfig::session, "session", shellSessionSchema()),
    };
    return s;
  }

  const Schema<AccessibilityConfig>& accessibilitySchema() {
    static const Schema<AccessibilityConfig> s = {
        field(&AccessibilityConfig::uiScale, "ui_scale", kScaleRange),
        field(&AccessibilityConfig::highContrast, "high_contrast"),
    };
    return s;
  }

} // namespace pollen::desktop::config::schema
