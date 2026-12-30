#include "catalog/panels.h"
#include "catalog/setting_fields.h"
#include "catalog/theme_index.h"
#include "icons/icon_theme_config.h"
#include "pollen-desktop-ipc/calendar.h"
#include "pollen-desktop-ipc/control_center.h"
#include "pollen-desktop-ipc/gtk.h"
#include "pollen-desktop-ipc/keybinds.h"
#include "pollen-desktop-ipc/launcher.h"
#include "pollen-desktop-ipc/qt.h"
#include "pollen-desktop-ipc/recording.h"
#include "pollen-desktop-ipc/scheme.h"
#include "pollen-desktop-ipc/screenshot.h"

#include <filesystem>
#include <glib.h>
#include <tuple>

namespace pollen {
  namespace {
    // Theme directories with an index.theme under each XDG data dir, by id, labeled with their Name.
    // `requiredKey` skips themes without it, such as cursor-only icon themes, which list no Directories.
    std::map<std::string, std::string>
    installedThemes(const char* subdir, const char* group, const char* requiredKey = nullptr) {
      std::map<std::string, std::string> names;
      auto scan = [&](const std::filesystem::path& root) {
        auto* dir = g_dir_open(root.c_str(), 0, nullptr);
        if (!dir) {
          return;
        }
        while (const char* id = g_dir_read_name(dir)) {
          if (auto name = themeLabel(root / id, group, requiredKey)) {
            names.try_emplace(id, std::move(*name));
          }
        }
        g_dir_close(dir);
      };
      if (std::string_view(subdir) == "icons") {
        for (const auto& root : icon_theme::baseDirs()) {
          scan(root);
        }
      } else {
        scan(std::filesystem::path(g_get_user_data_dir()) / subdir);
        for (const auto* dir = g_get_system_data_dirs(); *dir; ++dir) {
          scan(std::filesystem::path(*dir) / subdir);
        }
      }
      return names;
    }
  } // namespace

  const std::map<std::string, std::string>& soundThemes() {
    static const auto themes = [] {
      auto names = installedThemes("sounds", "Sound Theme");
      names.try_emplace("freedesktop", "freedesktop");
      return names;
    }();
    return themes;
  }

  std::map<std::string, std::string> iconThemes(std::string_view selected, std::string_view system) {
    std::map<std::string, std::string> choices;
    for (const auto& [id, name] : installedThemes("icons", "Icon Theme", "Directories")) {
      addThemeChoice(choices, name, id, selected, system);
    }
    return choices;
  }

  namespace {
    using namespace fields;
    constexpr auto desktop = Owner::Shell;

    void appearance(std::vector<Setting>& out) {
      Section theme{out, desktop, "appearance", "color-style", "theme."};
      theme.segments("shell_mode", {"Follow apps", "Dark", "Light", "Automatic"})
          .effect(Effect::Theme)
          .desktopToken("Follow apps", "follow")
          .desktopToken("Dark", "dark")
          .desktopToken("Light", "light")
          .desktopToken("Automatic", "auto");
      Section styles{out, desktop, "templates", "app-styles", "theme."};
      styles.select(pollen::desktop::ipc::gtk::key, {""})
          .labels(ChoiceSource::GtkThemes)
          .effect(Effect::Rebuild)
          .keywords = "adwaita adw-gtk3 widget style";
      styles.select(pollen::desktop::ipc::qt::widgetStyleKey, {""})
          .labels(ChoiceSource::QtWidgetStyles)
          .effect(Effect::Rebuild)
          .keywords = "kde qt widgets breeze darkly fusion";
      styles.select(pollen::desktop::ipc::qt::key, {""})
          .labels(ChoiceSource::QtColorSchemes)
          .effect(Effect::Rebuild)
          .keywords = "kde kcolorscheme qt palette";
      Section templates{out, desktop, "templates", "builtin-templates", "theme.templates."};
      templates.flag("enable_builtin_templates", true);
      templates.checks("builtin_ids", {}, {}).showWhen("theme.templates.enable_builtin_templates");
      templates.group = "community-templates";
      templates.flag("enable_community_templates", true);
      templates.checks("community_ids", {}, {}).showWhen("theme.templates.enable_community_templates");
      templates.checks("reload_approvals", {}, {}).unlisted();
      const StringList transitions{"Fade",   "Wipe",  "Disc",    "Stripes", "Zoom", "Honeycomb",
                                   "Vortex", "Pixel", "Diamond", "Golden",  "Melt", "CRT"};
      Section{out, desktop, "wallpaper", "transitions", "wallpaper."}.checks("transition", transitions, transitions);
    }

    void launcherSettings(std::vector<Setting>& out) {
      Section launcher{out, desktop, "launcher", "launcher", "shell.launcher."};
      launcher.segments("layout", enumChoices(pollen::desktop::ipc::kLauncherLayouts));
      launcher.select("default_view", enumChoices(pollen::desktop::ipc::kLauncherDefaultViews))
          .showWhen("shell.launcher.layout", std::string("full"));
      launcher.flag("categories", true).showWhen("shell.launcher.layout", std::string("simple"));
      launcher.flag("category_icons_only");
      launcher.slider("width", 760, 560, 1100, 10, " px").showUnless("shell.launcher.layout", std::string("simple"));
      launcher.segments("search_position", {"Bottom", "Top"})
          .showWhen("shell.launcher.layout", std::string("full"))
          .desktopToken("Bottom", "bottom")
          .desktopToken("Top", "top");
      const StringList paste{"Automatic", "Off", "Ctrl+V", "Ctrl+Shift+V", "Shift+Insert"};
      launcher.select("auto_paste", paste)
          .desktopToken("Automatic", "auto")
          .desktopToken("Off", "off")
          .desktopToken("Ctrl+V", "ctrl_v")
          .desktopToken("Ctrl+Shift+V", "ctrl_shift_v")
          .desktopToken("Shift+Insert", "shift_insert");
      Section clipboard{out, desktop, "clipboard", "clipboard", "shell."};
      clipboard.select("clipboard_auto_paste", paste)
          .showWhen("shell.clipboard_enabled")
          .desktopToken("Automatic", "auto")
          .desktopToken("Off", "off")
          .desktopToken("Ctrl+V", "ctrl_v")
          .desktopToken("Ctrl+Shift+V", "ctrl_shift_v")
          .desktopToken("Shift+Insert", "shift_insert");
    }

    void panels(std::vector<Setting>& out) {
      Section backdrop{out, desktop, "panels", "backdrop", "backdrop."};
      backdrop.flag("enabled");
      backdrop.percent("tint_intensity", 50).showWhen("backdrop.enabled").desktopPercent();
      for (const auto& info : panelInfos) {
        Section panel{out, desktop, "panels", std::string(info.group)};
        panel.segments(info.placement(), {"Floating", "Attached"}, info.attached ? 1 : 0).desktopChoices().unlisted();
        panel
            .select(
                info.position(),
                {"Automatic", "Center", "Top left", "Top center", "Top right", "Center left", "Center right",
                 "Bottom left", "Bottom center", "Bottom right"},
                info.attached ? 0 : 1
            )
            .desktopChoices()
            .desktopToken("Automatic", "auto")
            .unlisted();
        panel.flag(info.nearClick()).unlisted();
      }
      Section center{out, desktop, "control-center", "control-center", "control_center."};
      namespace home = pollen::desktop::ipc::control_center;
      center.items(home::kHomeLeft, home::defaultLeft()).effect(Effect::Rebuild).keywords = "left right home_right";
      center.items(home::kHomeRight, home::defaultRight()).unlisted();
      Section shot{out, desktop, "screenshots", "capture", "shell.screenshot."};
      shot.select("format", {"PNG", "JPEG", "WebP", "JPEG XL"})
          .desktopToken("PNG", "png")
          .desktopToken("JPEG", "jpeg")
          .desktopToken("WebP", "webp")
          .desktopToken("JPEG XL", "jxl");
      Section audio{out, desktop, "sound", "desktop-sounds", "audio."};
      StringList themes{"freedesktop"};
      for (const auto& [id, name] : soundThemes()) {
        if (id != "freedesktop") {
          themes.push_back(id);
        }
      }
      audio.select("sound_theme", std::move(themes)).labels(ChoiceSource::SoundThemes).showWhen("audio.enable_sounds");
      Section plugins{out, desktop, "plugin-sources", "sources-updates", "plugins."};
      plugins.select("auto_update", {"All sources", "Official only", "Off"})
          .desktopToken("All sources", "all")
          .desktopToken("Official only", "official")
          .desktopToken("Off", "none");
      plugins.checks("source", {}, {});
      plugins.page = "plugins";
      plugins.group = "enabled-plugins";
      plugins.items("enabled", {}).unlisted();
    }

    void recordingSettings(std::vector<Setting>& out) {
      namespace rec = pollen::desktop::ipc::recording;
      Section section{out, desktop, rec::page, "capture", std::string("shell.") + rec::section + "."};
      auto select = [&](const char* key, const auto& options, auto initial) -> Setting& {
        auto& field = section.select(key, enumChoices(options));
        for (const auto& option : options) {
          field.choiceLabelKeys.push_back(option.labelKey);
          if (option.value == initial) {
            field.initial = std::string(option.key);
          }
        }
        return field;
      };

      section.text(rec::directory).withPath(PathKind::Directory).asEssential();
      select(rec::container, rec::containers, rec::Container::Mp4).asEssential().effect(Effect::Rebuild);
      section.flag(rec::recordDesktopAudio, true).asEssential();
      section.flag(rec::recordMicrophone, false).asEssential().keywords = "mic input";
      section.select(rec::microphoneDevice, {""})
          .labels(ChoiceSource::RecordingInputs)
          .showWhen(section.prefix + rec::recordMicrophone)
          .asEssential();
      section.number(rec::frameRate, rec::defaultFrameRate, rec::minFrameRate, rec::maxFrameRate, " FPS").asEssential();
      section.flag(rec::showCursor, true).asEssential();

      section.group = "instant-replay";
      section
          .number(rec::replayDuration, rec::defaultReplayDuration, rec::minReplayDuration, rec::maxReplayDuration, " s")
          .asEssential();

      section.group = "recording-files";
      section.flag(rec::copyToClipboard);
      section.text(rec::filenamePattern);
      section.text(rec::replayFilenamePattern);

      section.group = "recording-video";
      const auto gpu = select(rec::encoder, rec::encoders, rec::Encoder::Gpu).initial;
      select(rec::videoCodec, rec::videoCodecs, rec::VideoCodec::H264)
          .labels(ChoiceSource::RecordingVideoCodecs)
          .showWhen(section.prefix + rec::encoder, gpu);
      select(rec::quality, rec::qualities, rec::Quality::VeryHigh);
      select(rec::frameRateMode, rec::frameRateModes, rec::FrameRateMode::Variable);

      section.group = "recording-audio";
      const std::vector<Condition> silent{
          Condition::equal(section.prefix + rec::recordDesktopAudio, false),
          Condition::equal(section.prefix + rec::recordMicrophone, false),
      };
      select(rec::audioCodec, rec::audioCodecs, rec::AudioCodec::Opus).hiddenWhen = silent;
      section.slider(rec::audioBitrate, 0, 0, rec::maxAudioBitrate, 16, " kbps").hiddenWhen = silent;
    }

    void calendarSettings(std::vector<Setting>& out) {
      constexpr auto pageId = pollen::desktop::ipc::calendar::page;
      Section sync{out, desktop, pageId, "calendar", "calendar."};
      sync.flag("enabled").asEssential().keywords = "sync";
      sync.slider("refresh_minutes", 15, 5, 240, 5, " min");
      sync.flag("dedupe_events");
      Section reminders{out, desktop, pageId, "calendar-reminders", "calendar.reminders."};
      reminders.flag("enabled", true).asEssential();
      reminders.visibleWhen = {Condition::whenTrue("calendar.reminders.enabled")};
      reminders.flag("use_event_reminders", true);
      reminders.slider("default_lead_minutes", 10, 0, 1440, 5, " min");
      reminders.text("all_day_digest_time", "09:00");
      Section display{out, desktop, pageId, "calendar-display", "control_center.calendar."};
      display.flag("show_week_numbers");
    }

    void session(std::vector<Setting>& out) {
      Section lid{out, Owner::Compositor, "startup", "laptop-lid", "events."};
      lid.text("lid_close");
      lid.text("lid_open");
      Section session{out, desktop, "power", "session-panel", "shell.session."};
      const StringList actions{"Lock", "Log out", "Lock and suspend", "Restart", "Shut down"};
      session
          .items(
              "actions", actions,
              {"Lock", "Log out", "Lock and suspend", "Restart", "Shut down", "Suspend", "Restart to firmware"}
          )
          .desktopToken("Log out", "logout")
          .desktopToken("Restart", "reboot")
          .desktopToken("Restart to firmware", "reboot_uefi")
          .desktopToken("Shut down", "shutdown");
      Section idle{out, desktop, "power", "when-idle", "idle.behavior."};
      idle.flag("lock-and-suspend.enabled").asEssential();
      idle.number("lock-and-suspend.timeout", 15, 1, 120, " min")
          .showWhen("idle.behavior.lock-and-suspend.enabled")
          .desktopMinutes()
          .asEssential();
    }
  } // namespace

  void addPaletteSettings(std::vector<Setting>& out) {
    using namespace fields;
    Section theme{out, Owner::Shell, "appearance", "color-style", "theme."};
    theme.segments("mode", {"Dark", "Light", "Automatic"})
        .asEssential()
        .effect(Effect::Theme)
        .desktopChoices()
        .desktopToken("Automatic", "auto");
    theme.segments("source", {"Built-in", "From wallpaper", "Community", "Custom"})
        .asEssential()
        .desktopToken("Built-in", "builtin")
        .desktopToken("From wallpaper", "wallpaper")
        .desktopChoices()
        .effect(Effect::Theme)
        .keywords = "theme accent colors scheme";
    theme.select("builtin", {"Pollen"})
        .asEssential()
        .showWhen("theme.source", std::string("Built-in"))
        .labels(ChoiceSource::Palettes)
        .effect(Effect::Theme);
    theme.text("community_palette", "Oxocarbon")
        .asEssential()
        .labels(ChoiceSource::CommunityPalettes)
        .effect(Effect::Theme)
        .showWhen("theme.source", std::string("Community"));
    theme.text("custom_palette")
        .asEssential()
        .effect(Effect::Theme)
        .labels(ChoiceSource::CustomPalettes)
        .showWhen("theme.source", std::string("Custom"));
    StringList schemes;
    for (auto name : pollen::desktop::theme::kSchemeNames) {
      schemes.emplace_back(name);
    }
    theme.select("wallpaper_scheme", std::move(schemes), pollen::desktop::theme::kDefaultSchemeIndex)
        .asEssential()
        .effect(Effect::Theme)
        .showWhen("theme.source", std::string("From wallpaper"));
    theme.segments("terminal_colors", {"Palette", "Standard"}, 0)
        .effect(Effect::Theme)
        .showWhen("theme.source", std::string("From wallpaper"))
        .desktopToken("Palette", "palette")
        .desktopToken("Standard", "standard");
  }

  namespace {
    Setting showOn(const std::string& prefix, std::string group) {
      return fields::toggle(
                 prefix + "follow_focused_output", "notifications", std::move(group), Owner::Shell, false,
                 "all active focused selected monitor output screen"
      )
          .orDisplaysIn(prefix + "monitors");
    }

    Setting shownDisplays(const std::string& prefix, std::string group) {
      const auto monitors = prefix + "monitors";
      Setting field{monitors, "notifications", std::move(group), Owner::Shell, Control::MultiSelect, StringList{}};
      field.keywords = "monitor output screen";
      field.enabledWhen = {Condition::equal(prefix + "follow_focused_output", false)};
      return std::move(field)
          .labels(ChoiceSource::Outputs)
          .showWhen(prefix + "follow_focused_output", false)
          .showUnless(monitors, StringList{});
    }

    // In page order.
    void notificationSettings(std::vector<Setting>& out) {
      using namespace fields;
      const auto indicator = [](const char* kind, bool enabled = true) {
        return toggle(std::string("osd.kinds.") + kind, "notifications", "osd", O::Shell, enabled, "indicator osd")
            .shareRow("settings.controls.indicators");
      };
      out.insert(
          out.end(),
          {
              choice(
                  "notification.position", "notifications", "alerts", O::Shell,
                  {"Top right", "Top left", "Top center", "Bottom right", "Bottom left", "Bottom center"}
              )
                  .desktopChoices()
                  .asEssential(),
              Setting(kNotificationFilters, "notifications", "alerts", O::Shell, Control::List, NotificationFilters{})
                  .effect(Effect::Rebuild)
                  .asEssential(),
              showOn("notification.", "alerts"),
              shownDisplays("notification.", "alerts"),
              range("notification.scale", "notifications", "alerts", O::Shell, 100, 50, 250, 5, "%").desktopPercent(),
              stepper("notification.max_visible", "notifications", "alerts", O::Shell, 0, 0, 20, 1, ""),
              toggle("notification.show_app_name", "notifications", "alerts", O::Shell, true),
              toggle("notification.show_actions", "notifications", "alerts", O::Shell, true),
              toggle("notification.enable_daemon", "notifications", "alerts", O::Shell, true),

              toggle("notification.group_by_app", "notifications", "history", O::Shell, true),
              toggle("notification.keep_dismissed_in_history", "notifications", "history", O::Shell, true),
              stepper("notification.history_retention_hours", "notifications", "history", O::Shell, 0, 0, 8760, 1, "h"),

              toggle("osd.enabled", "notifications", "osd", O::Shell, true),
              choice(
                  "osd.position", "notifications", "osd", O::Shell,
                  {"Top Right", "Top Left", "Top Center", "Bottom Right", "Bottom Left", "Bottom Center",
                   "Center Right", "Center Left", "Center"},
                  2
              )
                  .desktopChoices(),
              showOn("osd.", "osd"),
              shownDisplays("osd.", "osd"),
              range("osd.scale", "notifications", "osd", O::Shell, 100, 50, 250, 5, "%").desktopPercent(),
              stepper("osd.hide_delay_ms", "notifications", "osd", O::Shell, 1400, 250, 10000, 50, "ms"),
              indicator("volume"),
              indicator("brightness"),
              indicator("media"),
              indicator("keyboard_layout"),
              indicator("submap", false),
              indicator("lock_keys"),
          }
      );
    }
  } // namespace

  void addDesktopSettings(std::vector<Setting>& out) {
    using namespace fields;
    launcherSettings(out);
    notificationSettings(out);
    namespace keys = pollen::desktop::ipc::keybinds;
    Section shortcuts{out, O::Shell, "keybinds", "desktop-shortcuts", "keybinds."};
    for (const auto& entry : keys::actions) {
      StringList defaults;
      defaults.reserve(entry.defaults.size());
      for (const auto& chord : entry.defaults) {
        defaults.push_back(keyChordToString(chord));
      }
      shortcuts.items(std::string(entry.key), std::move(defaults))
          .unlisted()
          .shape(WireShape::StringOrList)
          .effect(Effect::Rebuild);
    }
    out.insert(
        out.end(),
        {
            toggle("theme.sync_color_scheme", "appearance", "color-style", O::Shell, true),
            colorPicker("shell.app_icon_color", "appearance", "interface", O::Shell, ""),
            choice("shell.icon_theme", "appearance", "interface", O::Shell, {""})
                .labels(ChoiceSource::IconThemes)
                .effect(Effect::Rebuild)
                .asEssential(),
            toggle("shell.settings_always_expanded", "appearance", "interface", O::Shell, false)
                .effect(Effect::Rebuild)
                .asEssential(),
            toggle("shell.button_borders", "appearance", "borders", O::Shell, true).effect(Effect::Theme),
            toggle("shell.input_borders", "appearance", "borders", O::Shell, true).effect(Effect::Theme),
            toggle("shell.popup_borders", "appearance", "borders", O::Shell, true).effect(Effect::Theme),
            toggle("shell.card_borders", "appearance", "borders", O::Shell, true).effect(Effect::Theme),
            toggle("shell.popup_shadows", "appearance", "borders", O::Shell, true).effect(Effect::Theme),
            colorPicker("wallpaper.fill_color", "wallpaper", "background", O::Shell, ""),
            entry("wallpaper.directory", "wallpaper", "wallpaper-details", O::Shell, "").withPath(PathKind::Directory),
            entry("wallpaper.directory_light", "wallpaper", "wallpaper-details", O::Shell, "")
                .withPath(PathKind::Directory),
            entry("wallpaper.directory_dark", "wallpaper", "wallpaper-details", O::Shell, "")
                .withPath(PathKind::Directory),
            toggle("wallpaper.per_monitor_directories", "wallpaper", "wallpaper-details", O::Shell, false),
            toggle("wallpaper.automation.recursive", "wallpaper", "wallpaper-details", O::Shell, false),
            toggle("shell.umbriel_overview_type_to_launch_enabled", "overview", "workspace-overview", O::Shell, true),
            toggle("shell.screen_corners.enabled", "appearance", "screen-corners", O::Shell, false),
            range("shell.screen_corners.size", "appearance", "screen-corners", O::Shell, 32, 1, 100, 1, ""),
            toggle("shell.launcher.app_grid", "launcher", "launcher", O::Shell, false),
            toggle("shell.launcher.compact", "launcher", "launcher", O::Shell, false),
            toggle("shell.launcher.show_app_actions", "launcher", "launcher", O::Shell, false),
            toggle("shell.launcher.fetch_exchange_rates", "launcher", "launcher", O::Shell, true),
            toggle("shell.launcher.sort_by_usage", "launcher", "launcher", O::Shell, true),
            list("shell.launcher.pinned", "launcher", "launcher", O::Shell, {}).labels(ChoiceSource::Applications),
            entry("shell.date_format", kRegionTimePage, "date-time", O::Shell, "%A, %x"),
            toggle("location.auto_locate", "general", "location", O::Shell, false).asEssential(),
            entry("location.address", "general", "location", O::Shell, "").asEssential(),
            toggle("location.custom_schedule", "general", "location", O::Shell, false),
            entry("location.sunrise", "general", "location", O::Shell, ""),
            entry("location.sunset", "general", "location", O::Shell, ""),
            toggle("weather.enabled", "general", "weather", O::Shell, true),
            toggle("brightness.enable_scheduled_brightness", "nightlight", "brightness", O::Shell, false),
            range("brightness.scheduled_day_brightness", "nightlight", "brightness", O::Shell, 100, 0, 100, 1, "%")
                .desktopPercent(),
            range("brightness.scheduled_night_brightness", "nightlight", "brightness", O::Shell, 50, 0, 100, 1, "%")
                .desktopPercent(),
            range(
                "shell.material.background_opacity", "shared-appearance", "shell-material", O::Shell, 100, 0, 100, 1,
                "%"
            )
                .desktopPercent()
                .asEssential(),
            toggle("shell.material.compositor_blur", "shared-appearance", "shell-material", O::Shell, true)
                .asEssential(),
            toggle("shell.material.shadow", "shared-appearance", "shell-material", O::Shell, true).asEssential(),
            colorPicker("shell.material.outline", "shared-appearance", "shell-material", O::Shell, "outline_variant")
                .asEssential(),
            range(
                "shell.material.outline_width", "shared-appearance", "shell-material", O::Shell, 0, 0, 200, 5,
                " × 0.1 px"
            )
                .desktopTenths()
                .asEssential(),
            segmented(
                "shell.panel.transparency_mode", "panels", "floating-panels", O::Shell, {"Solid", "Soft", "Glass"}, 0
            )
                .desktopToken("Solid", "solid")
                .desktopToken("Soft", "soft")
                .desktopToken("Glass", "glass"),
            toggle("shell.panel.borders", "panels", "floating-panels", O::Shell, true),
            toggle("shell.panel.shadow", "panels", "floating-panels", O::Shell, true),
            range("shell.screen_frame.thickness", "screen-frame", "screen-frame", O::Shell, 0, 0, 32, 1, " px")
                .asEssential(),
            range("shell.screen_frame.radius", "screen-frame", "screen-frame", O::Shell, 12, 0, 100, 1, " px")
                .asEssential(),
            toggle("shell.session.grid", "power", "session-panel", O::Shell, false),
            toggle("shell.session.show_shortcuts", "power", "session-panel", O::Shell, true),
            stepper("idle.pre_action_fade_seconds", "power", "when-idle", O::Shell, 2, 0, 30, 1, "s"),
            toggle("audio.enable_volume_sounds", "sound", "desktop-sounds", O::Shell, true),
            toggle("audio.enable_notification_sounds", "sound", "desktop-sounds", O::Shell, true),
            toggle("audio.enable_power_sounds", "sound", "desktop-sounds", O::Shell, true),
            toggle("audio.enable_screenshot_sounds", "sound", "desktop-sounds", O::Shell, true),
            toggle("audio.enable_overdrive", "sound", "volume-limit", O::Shell, false)
                .effect(Effect::Rebuild)
                .unlisted(),
            list(
                "shell.mpris.blacklist", "sound", "media-controls", O::Shell, {},
                "mpris blacklist ignore exclude now playing music"
            )
                .labels(ChoiceSource::Applications),
            range("brightness.minimum_brightness", "nightlight", "brightness", O::Shell, 0, 0, 100, 1, "%")
                .desktopPercent(),
            toggle("brightness.sync_all_monitors", "nightlight", "brightness", O::Shell, false),
            entry("shell.avatar_path", "profile", "picture", O::Shell, "")
                .effect(Effect::Chrome)
                .withPath(PathKind::Image, "/var/lib/AccountsService/icons"),
            toggle("shell.clipboard_confirm_clear_history", "clipboard", "clipboard", O::Shell, true),
            toggle("shell.screenshot.freeze_screen", "screenshots", "capture", O::Shell, true),
            toggle("shell.screenshot.confirm_region", "screenshots", "capture-area", O::Shell, false),
            toggle("shell.screenshot.remember_last_region", "screenshots", "capture-area", O::Shell, false),
            choice(
                "shell.screenshot.region_modifier", "screenshots", "capture-area", O::Shell,
                enumChoices(pollen::desktop::ipc::kScreenshotRegionModifiers)
            ),
            toggle("shell.screenshot.show_cursor", "screenshots", "capture", O::Shell, false),
            toggle("shell.screenshot.annotate", "screenshots", "capture", O::Shell, false),
            toggle("shell.screenshot.copy_to_clipboard", "screenshots", "capture", O::Shell, true).asEssential(),
            toggle("shell.screenshot.save_to_file", "screenshots", "capture", O::Shell, true).asEssential(),
            entry("shell.screenshot.directory", "screenshots", "capture", O::Shell, "").withPath(PathKind::Directory),
            range("shell.screenshot.quality", "screenshots", "capture", O::Shell, 90, 1, 100, 1, ""),
            range("battery.warning_threshold", "power", "battery", O::Shell, 10, 0, 100, 1, ""),
        }
    );
    appearance(out);
    panels(out);
    recordingSettings(out);
    calendarSettings(out);
    session(out);
  }
} // namespace pollen
