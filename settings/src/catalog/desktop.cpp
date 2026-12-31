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
      templates.flag("enable_builtin_templates");
      templates.checks("builtin_ids", {}).showWhen("theme.templates.enable_builtin_templates");
      templates.group = "community-templates";
      templates.flag("enable_community_templates");
      templates.checks("community_ids", {}).showWhen("theme.templates.enable_community_templates");
      templates.checks("reload_approvals", {}).unlisted();
      const StringList transitions{"Fade",   "Wipe",  "Disc",    "Stripes", "Zoom", "Honeycomb",
                                   "Vortex", "Pixel", "Diamond", "Golden",  "Melt", "CRT"};
      Section{out, desktop, "wallpaper", "transitions", "wallpaper."}.checks("transition", transitions);
    }

    void launcherSettings(std::vector<Setting>& out) {
      Section launcher{out, desktop, "launcher", "launcher", "shell.launcher."};
      launcher.segments("layout", enumChoices(pollen::desktop::ipc::kLauncherLayouts));
      launcher.select("default_view", enumChoices(pollen::desktop::ipc::kLauncherDefaultViews))
          .showWhen("shell.launcher.layout", std::string("full"));
      launcher.flag("categories").showWhen("shell.launcher.layout", std::string("simple"));
      launcher.flag("category_icons_only");
      launcher.slider("width", 10, " px").showUnless("shell.launcher.layout", std::string("simple"));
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
      backdrop.percent("tint_intensity").showWhen("backdrop.enabled").desktopPercent();
      for (const auto& info : panelInfos) {
        Section panel{out, desktop, "panels", std::string(info.group)};
        panel.segments(info.placement(), {"Floating", "Attached"}).desktopChoices().unlisted();
        panel
            .select(
                info.position(),
                {"Automatic", "Center", "Top left", "Top center", "Top right", "Center left", "Center right",
                 "Bottom left", "Bottom center", "Bottom right"}
            )
            .desktopChoices()
            .desktopToken("Automatic", "auto")
            .unlisted();
        panel.flag(info.nearClick()).unlisted();
      }
      Section center{out, desktop, "control-center", "control-center", "control_center."};
      namespace home = pollen::desktop::ipc::control_center;
      center.items(home::kHomeLeft).effect(Effect::Rebuild).keywords = "left right home_right";
      center.items(home::kHomeRight).unlisted();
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
      plugins.checks("source", {});
      plugins.page = "plugins";
      plugins.group = "enabled-plugins";
      plugins.items("enabled").unlisted();
    }

    void recordingSettings(std::vector<Setting>& out) {
      namespace rec = pollen::desktop::ipc::recording;
      Section section{out, desktop, rec::page, "capture", std::string("shell.") + rec::section + "."};
      auto select = [&](const char* key, const auto& options) -> Setting& {
        auto& field = section.select(key, enumChoices(options));
        for (const auto& option : options) {
          field.choiceLabelKeys.push_back(option.labelKey);
        }
        return field;
      };

      section.text(rec::directory).withPath(PathKind::Directory).asEssential();
      select(rec::container, rec::containers).asEssential().effect(Effect::Rebuild);
      section.flag(rec::recordDesktopAudio).asEssential();
      section.flag(rec::recordMicrophone).asEssential().keywords = "mic input";
      section.select(rec::microphoneDevice, {""})
          .labels(ChoiceSource::RecordingInputs)
          .showWhen(section.prefix + rec::recordMicrophone)
          .asEssential();
      section.number(rec::frameRate, " FPS").asEssential();
      section.flag(rec::showCursor).asEssential();

      section.group = "instant-replay";
      section.number(rec::replayDuration, " s").asEssential();

      section.group = "recording-files";
      section.flag(rec::copyToClipboard);
      section.text(rec::filenamePattern);
      section.text(rec::replayFilenamePattern);

      section.group = "recording-video";
      select(rec::encoder, rec::encoders);
      const std::string gpu(std::ranges::find(rec::encoders, rec::Encoder::Gpu, [](const auto& o) {
                              return o.value;
                            })->key);
      select(rec::videoCodec, rec::videoCodecs)
          .labels(ChoiceSource::RecordingVideoCodecs)
          .showWhen(section.prefix + rec::encoder, gpu);
      select(rec::quality, rec::qualities);
      select(rec::frameRateMode, rec::frameRateModes);

      section.group = "recording-audio";
      const std::vector<Condition> silent{
          Condition::equal(section.prefix + rec::recordDesktopAudio, false),
          Condition::equal(section.prefix + rec::recordMicrophone, false),
      };
      select(rec::audioCodec, rec::audioCodecs).hiddenWhen = silent;
      section.slider(rec::audioBitrate, 16, " kbps").hiddenWhen = silent;
    }

    void calendarSettings(std::vector<Setting>& out) {
      constexpr auto pageId = pollen::desktop::ipc::calendar::page;
      Section sync{out, desktop, pageId, "calendar", "calendar."};
      sync.flag("enabled").asEssential().keywords = "sync";
      sync.slider("refresh_minutes", 5, " min");
      sync.flag("dedupe_events");
      Section reminders{out, desktop, pageId, "calendar-reminders", "calendar.reminders."};
      reminders.flag("enabled").asEssential();
      reminders.visibleWhen = {Condition::whenTrue("calendar.reminders.enabled")};
      reminders.flag("use_event_reminders");
      reminders.slider("default_lead_minutes", 5, " min");
      reminders.text("all_day_digest_time");
      Section display{out, desktop, pageId, "calendar-display", "control_center.calendar."};
      display.flag("show_week_numbers");
    }

    void session(std::vector<Setting>& out) {
      Section lid{out, Owner::Compositor, "startup", "laptop-lid", "events."};
      lid.text("lid_close");
      lid.text("lid_open");
      Section session{out, desktop, "power", "session-panel", "shell.session."};
      session
          .items(
              "actions",
              {"Lock", "Log out", "Lock and suspend", "Restart", "Shut down", "Suspend", "Restart to firmware"}
          )
          .desktopToken("Log out", "logout")
          .desktopToken("Restart", "reboot")
          .desktopToken("Restart to firmware", "reboot_uefi")
          .desktopToken("Shut down", "shutdown");
      Section idle{out, desktop, "power", "when-idle", "idle.behavior."};
      idle.flag("lock-and-suspend.enabled").asEssential();
      idle.number("lock-and-suspend.timeout", " min")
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
    theme.text("community_palette")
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
    theme.select("wallpaper_scheme", std::move(schemes))
        .asEssential()
        .effect(Effect::Theme)
        .showWhen("theme.source", std::string("From wallpaper"));
    theme.segments("terminal_colors", {"Palette", "Standard"})
        .effect(Effect::Theme)
        .showWhen("theme.source", std::string("From wallpaper"))
        .desktopToken("Palette", "palette")
        .desktopToken("Standard", "standard");
  }

  namespace {
    Setting showOn(const std::string& prefix, std::string group) {
      return fields::toggle(
                 prefix + "follow_focused_output", "notifications", std::move(group), Owner::Shell,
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
      const auto indicator = [](const char* kind) {
        return toggle(std::string("osd.kinds.") + kind, "notifications", "osd", Owner::Shell, "indicator osd")
            .shareRow("settings.controls.indicators");
      };
      out.insert(
          out.end(),
          {
              choice(
                  "notification.position", "notifications", "alerts", Owner::Shell,
                  {"Top right", "Top left", "Top center", "Bottom right", "Bottom left", "Bottom center"}
              )
                  .desktopChoices()
                  .asEssential(),
              Setting(
                  kNotificationFilters, "notifications", "alerts", Owner::Shell, Control::List, NotificationFilters{}
              )
                  .guiOnly()
                  .effect(Effect::Rebuild)
                  .asEssential(),
              showOn("notification.", "alerts"),
              shownDisplays("notification.", "alerts"),
              range("notification.scale", "notifications", "alerts", Owner::Shell, 5, "%").desktopPercent(),
              range("notification.background_opacity", "notifications", "alerts", Owner::Shell, 1, "%")
                  .desktopPercent(),
              stepper("notification.max_visible", "notifications", "alerts", Owner::Shell, 1, ""),
              toggle("notification.show_app_name", "notifications", "alerts", Owner::Shell),
              toggle("notification.show_actions", "notifications", "alerts", Owner::Shell),
              toggle("notification.enable_daemon", "notifications", "alerts", Owner::Shell),

              toggle("notification.group_by_app", "notifications", "history", Owner::Shell),
              toggle("notification.keep_dismissed_in_history", "notifications", "history", Owner::Shell),
              stepper("notification.history_retention_hours", "notifications", "history", Owner::Shell, 1, "h"),

              toggle("osd.enabled", "notifications", "osd", Owner::Shell),
              choice(
                  "osd.position", "notifications", "osd", Owner::Shell,
                  {"Top Right", "Top Left", "Top Center", "Bottom Right", "Bottom Left", "Bottom Center",
                   "Center Right", "Center Left", "Center"}
              )
                  .desktopChoices(),
              showOn("osd.", "osd"),
              shownDisplays("osd.", "osd"),
              range("osd.scale", "notifications", "osd", Owner::Shell, 5, "%").desktopPercent(),
              range("osd.background_opacity", "notifications", "osd", Owner::Shell, 1, "%").desktopPercent(),
              stepper("osd.hide_delay_ms", "notifications", "osd", Owner::Shell, 50, "ms"),
              indicator("volume"),
              indicator("brightness"),
              indicator("media"),
              indicator("keyboard_layout"),
              indicator("submap"),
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
    Section shortcuts{out, Owner::Shell, "keybinds", "desktop-shortcuts", "keybinds."};
    for (const auto& entry : keys::actions) {
      shortcuts.items(std::string(entry.key)).unlisted().shape(WireShape::StringOrList).effect(Effect::Rebuild);
    }
    out.insert(
        out.end(),
        {
            toggle("theme.sync_color_scheme", "appearance", "color-style", Owner::Shell),
            colorPicker("shell.app_icon_color", "appearance", "interface", Owner::Shell),
            choice("shell.icon_theme", "appearance", "interface", Owner::Shell, {""})
                .labels(ChoiceSource::IconThemes)
                .effect(Effect::Rebuild)
                .asEssential(),
            toggle("shell.settings_always_expanded", "appearance", "interface", Owner::Shell)
                .effect(Effect::Rebuild)
                .asEssential(),
            toggle("shell.button_borders", "appearance", "borders", Owner::Shell).effect(Effect::Theme),
            toggle("shell.input_borders", "appearance", "borders", Owner::Shell).effect(Effect::Theme),
            toggle("shell.popup_borders", "appearance", "borders", Owner::Shell).effect(Effect::Theme),
            toggle("shell.card_borders", "appearance", "borders", Owner::Shell).effect(Effect::Theme),
            toggle("shell.popup_shadows", "appearance", "borders", Owner::Shell).effect(Effect::Theme),
            colorPicker("wallpaper.fill_color", "wallpaper", "background", Owner::Shell),
            entry("wallpaper.directory", "wallpaper", "wallpaper-details", Owner::Shell).withPath(PathKind::Directory),
            entry("wallpaper.directory_light", "wallpaper", "wallpaper-details", Owner::Shell)
                .withPath(PathKind::Directory),
            entry("wallpaper.directory_dark", "wallpaper", "wallpaper-details", Owner::Shell)
                .withPath(PathKind::Directory),
            toggle("wallpaper.per_monitor_directories", "wallpaper", "wallpaper-details", Owner::Shell),
            toggle("wallpaper.automation.recursive", "wallpaper", "wallpaper-details", Owner::Shell),
            toggle("shell.umbriel_overview_type_to_launch_enabled", "overview", "workspace-overview", Owner::Shell),
            toggle("shell.screen_corners.enabled", "appearance", "screen-corners", Owner::Shell),
            range("shell.screen_corners.size", "appearance", "screen-corners", Owner::Shell, 1, ""),
            toggle("shell.launcher.app_grid", "launcher", "launcher", Owner::Shell),
            toggle("shell.launcher.compact", "launcher", "launcher", Owner::Shell),
            toggle("shell.launcher.show_app_actions", "launcher", "launcher", Owner::Shell),
            toggle("shell.launcher.fetch_exchange_rates", "launcher", "launcher", Owner::Shell),
            toggle("shell.launcher.sort_by_usage", "launcher", "launcher", Owner::Shell),
            list("shell.launcher.pinned", "launcher", "launcher", Owner::Shell).labels(ChoiceSource::Applications),
            entry("shell.date_format", kRegionTimePage, "date-time", Owner::Shell),
            toggle("location.auto_locate", "general", "location", Owner::Shell).asEssential(),
            entry("location.address", "general", "location", Owner::Shell).asEssential(),
            toggle("location.custom_schedule", "general", "location", Owner::Shell),
            entry("location.sunrise", "general", "location", Owner::Shell),
            entry("location.sunset", "general", "location", Owner::Shell),
            toggle("weather.enabled", "general", "weather", Owner::Shell),
            toggle("brightness.enable_scheduled_brightness", "nightlight", "brightness", Owner::Shell),
            range("brightness.scheduled_day_brightness", "nightlight", "brightness", Owner::Shell, 1, "%")
                .desktopPercent(),
            range("brightness.scheduled_night_brightness", "nightlight", "brightness", Owner::Shell, 1, "%")
                .desktopPercent(),
            range("shell.material.background_opacity", "shared-appearance", "shell-material", Owner::Shell, 1, "%")
                .desktopPercent()
                .asEssential(),
            toggle("shell.material.compositor_blur", "shared-appearance", "shell-material", Owner::Shell).asEssential(),
            toggle("shell.material.shadow", "shared-appearance", "shell-material", Owner::Shell).asEssential(),
            colorPicker("shell.material.outline", "shared-appearance", "shell-material", Owner::Shell).asEssential(),
            range("shell.material.outline_width", "shared-appearance", "shell-material", Owner::Shell, 5, " × 0.1 px")
                .desktopTenths()
                .asEssential(),
            segmented(
                "shell.panel.transparency_mode", "panels", "floating-panels", Owner::Shell, {"Solid", "Soft", "Glass"}
            )
                .desktopToken("Solid", "solid")
                .desktopToken("Soft", "soft")
                .desktopToken("Glass", "glass"),
            toggle("shell.panel.borders", "panels", "floating-panels", Owner::Shell),
            toggle("shell.panel.shadow", "panels", "floating-panels", Owner::Shell),
            range("shell.screen_frame.thickness", "screen-frame", "screen-frame", Owner::Shell, 1, " px").asEssential(),
            range("shell.screen_frame.radius", "screen-frame", "screen-frame", Owner::Shell, 1, " px").asEssential(),
            toggle("shell.session.grid", "power", "session-panel", Owner::Shell),
            toggle("shell.session.show_shortcuts", "power", "session-panel", Owner::Shell),
            stepper("idle.pre_action_fade_seconds", "power", "when-idle", Owner::Shell, 1, "s"),
            toggle("audio.enable_volume_sounds", "sound", "desktop-sounds", Owner::Shell),
            toggle("audio.enable_notification_sounds", "sound", "desktop-sounds", Owner::Shell),
            toggle("audio.enable_power_sounds", "sound", "desktop-sounds", Owner::Shell),
            toggle("audio.enable_screenshot_sounds", "sound", "desktop-sounds", Owner::Shell),
            toggle("audio.enable_overdrive", "sound", "volume-limit", Owner::Shell).effect(Effect::Rebuild).unlisted(),
            list(
                "shell.mpris.blacklist", "sound", "media-controls", Owner::Shell,
                "mpris blacklist ignore exclude now playing music"
            )
                .labels(ChoiceSource::Applications),
            range("brightness.minimum_brightness", "nightlight", "brightness", Owner::Shell, 1, "%").desktopPercent(),
            toggle("brightness.sync_all_monitors", "nightlight", "brightness", Owner::Shell),
            entry("shell.avatar_path", "profile", "picture", Owner::Shell)
                .effect(Effect::Chrome)
                .withPath(PathKind::Image, "/var/lib/AccountsService/icons"),
            toggle("shell.clipboard_confirm_clear_history", "clipboard", "clipboard", Owner::Shell),
            toggle("shell.screenshot.freeze_screen", "screenshots", "capture", Owner::Shell),
            toggle("shell.screenshot.confirm_region", "screenshots", "capture-area", Owner::Shell),
            toggle("shell.screenshot.remember_last_region", "screenshots", "capture-area", Owner::Shell),
            choice(
                "shell.screenshot.region_modifier", "screenshots", "capture-area", Owner::Shell,
                enumChoices(pollen::desktop::ipc::kScreenshotRegionModifiers)
            ),
            toggle("shell.screenshot.show_cursor", "screenshots", "capture", Owner::Shell),
            toggle("shell.screenshot.annotate", "screenshots", "capture", Owner::Shell),
            toggle("shell.screenshot.copy_to_clipboard", "screenshots", "capture", Owner::Shell).asEssential(),
            toggle("shell.screenshot.save_to_file", "screenshots", "capture", Owner::Shell).asEssential(),
            entry("shell.screenshot.directory", "screenshots", "capture", Owner::Shell).withPath(PathKind::Directory),
            range("shell.screenshot.quality", "screenshots", "capture", Owner::Shell, 1, ""),
            range("battery.warning_threshold", "power", "battery", Owner::Shell, 1, ""),
        }
    );
    appearance(out);
    panels(out);
    recordingSettings(out);
    calendarSettings(out);
    session(out);
  }
} // namespace pollen
