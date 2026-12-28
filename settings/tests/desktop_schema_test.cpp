#include "backends/desktop/store.h"
#include "features/widgets/widget_labels.h"
#include "model/model.h"
#include "pollen-desktop-ipc/calendar.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/recording.h"
#include "test_check.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <print>

using namespace pollen;

// The desktop IPC test owns the temporary server. Never use the session socket.
int main(int argc, char** argv) {
  TEST_CHECK(argc == 2);
  const std::filesystem::path dir(argv[1]);
  const auto socket = (dir / "pollen-desktop.sock").string();
  ::setenv("POLLEN_DESKTOP_SOCKET", socket.c_str(), 1);
  desktop::Store store(socket);
  TEST_CHECK(store.read().value().path == (dir / "state/pollen/pollen.toml").string());
  for (const auto& theme : {dir / ".icons/pollen-one", dir / "data/icons/pollen-two"}) {
    std::filesystem::create_directories(theme);
    std::ofstream(theme / "index.theme") << "[Icon Theme]\nName=Pollen variant\nDirectories=scalable/apps\n";
  }
  Model model;
  TEST_CHECK(store.load(model));
  {
    auto layout = model;
    const auto all = matchingPickerOptions(layout, "bar.end", "");
    TEST_CHECK(std::ranges::none_of(all, [](const auto& item) { return !item.choice.empty(); }));
    const auto ram = matchingPickerOptions(layout, "bar.end", "RAM");
    const auto used = std::ranges::find(ram, "ram_used", &PickerOption::choice);
    TEST_CHECK(used != ram.end());
    const auto mic = matchingPickerOptions(layout, "bar.end", "microphone");
    TEST_CHECK(mic.size() == 1 && mic.front().choice == "input");
    const auto first = layout.addWidget(used->value, used->choice);
    const auto second = layout.addWidget(used->value, used->choice);
    const auto input = layout.addWidget(mic.front().value, mic.front().choice);
    TEST_CHECK(layout.set(setting("bar.end"), StringList{first, second, input}));
    const auto labels = widgetOptions(layout);
    TEST_CHECK(labels.at(first).label == used->label + " 1");
    TEST_CHECK(labels.at(second).label == used->label + " 2");
    TEST_CHECK(labels.at(input).label == mic.front().label);
    layout.selectWidget(second);
    TEST_CHECK(layout.set(setting("widget.sysmon.stat"), std::string("cpu_temp")));
    const auto changed = widgetOptions(layout);
    TEST_CHECK(changed.at(first).label == used->label);
    TEST_CHECK(changed.at(second).label.contains("CPU Temperature"));
  }
  TEST_CHECK(model.builtinTemplates.size() == 1 && model.builtinTemplates.front().id == "gtk3");
  TEST_CHECK(model.builtinTemplates.front().name == "GTK 3");
  {
    Model m;
    for (const auto& field : widgetSettings()) {
      TEST_CHECK(field.storage == Storage::Widget && !field.widgetType.empty() && !field.title().empty());
      TEST_CHECK(field.inheritsFrom.empty() || setting(field.inheritsFrom).surface());
      TEST_CHECK(field.fontFamilyFrom.empty() || setting(field.fontFamilyFrom).control == Control::FontFamily);
      for (const auto* conditions : {&field.widget->any, &field.widget->all}) {
        for (const auto& condition : *conditions) {
          TEST_CHECK(setting(condition.id).widgetType == field.widgetType);
        }
      }
    }
    TEST_CHECK(setting("widget.clock.color").control == Control::Color);
    TEST_CHECK(setting("widget.volume.device").control == Control::Segmented);
    TEST_CHECK(setting("widget.sysmon.stat").control == Control::Choice);
    m.selectWidget("workspaces");
    const auto& monitors = setting("widget.workspaces.monitors");
    TEST_CHECK(m.set(monitors, StringList{"HDMI-A-1", "*"}));
    TEST_CHECK(!m.set(monitors, StringList{"HDMI-A-1", "HDMI-A-1"}));
    m.selectWidget("media");
    const auto& placeholder = setting("widget.media.show_glyph");
    TEST_CHECK(m.isVisible(placeholder) && m.set(setting("widget.media.hide_album_art"), true));
    TEST_CHECK(!m.isVisible(placeholder));

    m.selectWidget("dock");
    const auto& combine = setting("widget.dock.combine_by_app");
    const auto& groups = setting("widget.dock.group_by_workspace");
    const auto& content = setting("widget.dock.workspace_group_content");
    const auto& title = setting("widget.dock.show_window_title");
    const auto& capsule = setting("widget.dock.workspace_group_capsule");
    const auto& label = setting("widget.dock.workspace_label");
    const auto& badge = setting("widget.dock.workspace_label_badge");
    const auto& placement = setting("widget.dock.workspace_label_placement");
    TEST_CHECK(m.isVisible(combine) && m.isVisible(title) && !m.isVisible(content));
    TEST_CHECK(!m.isVisible(capsule) && !m.isVisible(badge) && !m.isVisible(placement));
    TEST_CHECK(m.set(groups, true) && m.isVisible(content) && !m.isVisible(title));
    TEST_CHECK(m.isVisible(badge) && m.isVisible(placement));
    TEST_CHECK(m.set(badge, true) && m.set(placement, std::string("centered")));
    TEST_CHECK(m.set(label, std::string("none")) && m.isVisible(capsule));
    TEST_CHECK(!m.isVisible(badge) && !m.isVisible(placement));
    for (const auto* source : {"number", "id", "name"}) {
      TEST_CHECK(m.set(label, std::string(source)) && m.isVisible(badge) && m.isVisible(placement));
      TEST_CHECK(m.get(badge) == Value(true) && m.get(placement) == Value(std::string("centered")));
    }
    TEST_CHECK(!m.set(content, std::string("invalid")));
    TEST_CHECK(m.set(content, std::string("dots")) && !m.isVisible(combine));
    TEST_CHECK(m.set(groups, false) && m.isVisible(combine));
    TEST_CHECK(m.set(groups, true) && m.set(setting("widget.dock.show_running"), false));
    TEST_CHECK(!m.isVisible(groups) && !m.isVisible(content) && !m.isVisible(combine));
    TEST_CHECK(!m.isVisible(capsule) && !m.isVisible(badge) && !m.isVisible(placement));
    TEST_CHECK(m.isVisible(setting("widget.dock.show_all_outputs")) && m.isVisible(title));
    TEST_CHECK(m.set(setting("bar.position"), std::string("Right")) && !m.isVisible(title));
    const auto& appearance = setting("widget.dock.appearance");
    const auto checkEffects = [&](bool visible) {
      TEST_CHECK(m.isVisible(setting("widget.dock.magnification_scale")) == visible);
      TEST_CHECK(m.isVisible(setting("widget.dock.icon_shadow")) == visible);
    };
    checkEffects(false);
    TEST_CHECK(m.set(appearance, std::string("magnified")));
    checkEffects(true);
    TEST_CHECK(m.set(appearance, std::string("compact")));
    checkEffects(false);
  }
  const auto save = [&] {
    const auto result = store.save(model);
    if (!result) {
      std::println(stderr, "{}", result.error());
    }
    TEST_CHECK(result && !model.barsPending());
  };
  const auto& parent = setting("keybinds.parent_folder");
  TEST_CHECK(model.set(parent, StringList{"BackSpace", "Ctrl+Up"}));
  save();
  TEST_CHECK(store.load(model) && model.get(parent) == Value(StringList{"BackSpace", "Ctrl+Up"}));
  model.state.reset(parent.id);
  save();
  TEST_CHECK(store.load(model) && !model.changed(parent) && model.get(parent) == parent.initial);
  TEST_CHECK(model.fontFamily(setting("shell.font.family")) == "Test Four");
  TEST_CHECK(!model.fontFamily(setting("shell.font.monospace")).empty());
  TEST_CHECK(model.set(setting("shell.font.monospace"), std::string("Unlisted Mono")));
  TEST_CHECK(model.set(setting("shell.font.size"), 15));
  save();
  TEST_CHECK(store.load(model) && model.get("shell.font.monospace") == Value{"Unlisted Mono"});
  TEST_CHECK(model.fontFamily(setting("shell.font.monospace")) == "Unlisted Mono");
  TEST_CHECK(model.get("shell.font.size") == Value{15} && model.get("shell.font.family") == Value{""});
  TEST_CHECK(model.resetPage("appearance"));
  save();
  TEST_CHECK(
      store.load(model) && model.get("shell.font.monospace") == Value{""} && model.get("shell.font.size") == Value{14}
  );

  const auto& icons = setting("shell.icon_theme");
  TEST_CHECK(store.iconTheme(model) == "Test-gtk4" && model.get(icons) == Value{""});
  TEST_CHECK(model.set(icons, std::string("Removed icon theme")));
  TEST_CHECK(store.iconTheme(model) == "Removed icon theme");
  save();
  TEST_CHECK(store.load(model) && model.get(icons) == Value{"Removed icon theme"});
  TEST_CHECK(model.resetPage("appearance"));
  save();
  TEST_CHECK(store.load(model) && model.get(icons) == Value{""} && store.iconTheme(model) == "Test-gtk4");
  TEST_CHECK(iconThemes("", "pollen-two").at("Pollen variant") == "pollen-two");
  TEST_CHECK(iconThemes("pollen-one", "pollen-two").at("Pollen variant") == "pollen-one");
  TEST_CHECK(iconThemes("pollen-two", "pollen-one").at("Pollen variant") == "pollen-two");

  const auto gtk = desktop::ipc::gtkThemes(socket, std::chrono::steady_clock::now() + std::chrono::seconds(2));
  TEST_CHECK(gtk && gtk->themes.at("Test Theme").gtk3 && gtk->themes.at("Test Theme").gtk4);
  const auto& theme = setting("theme.gtk_theme");
  TEST_CHECK(theme.page == "templates" && theme.source == ChoiceSource::GtkThemes);
  const auto& style = setting("theme.qt_widget_style");
  TEST_CHECK(style.page == "templates" && style.source == ChoiceSource::QtWidgetStyles);
  TEST_CHECK(model.set(style, std::string("Fusion")));
  const auto& qt = setting("theme.qt_color_scheme");
  TEST_CHECK(qt.page == "templates" && qt.source == ChoiceSource::QtColorSchemes);
  TEST_CHECK(model.set(qt, std::string("Night-Sky")));
  TEST_CHECK(model.set(theme, std::string("Theme no longer installed")));
  save();
  TEST_CHECK(store.load(model) && model.get(theme) == Value{"Theme no longer installed"});
  TEST_CHECK(model.get(qt) == Value{"Night-Sky"});
  TEST_CHECK(model.get(style) == Value{"Fusion"});
  TEST_CHECK(model.set(style, std::string{}));
  save();
  TEST_CHECK(store.load(model) && model.get(style) == Value{""} && model.get(qt) == Value{"Night-Sky"});
  TEST_CHECK(model.resetPage("templates"));
  save();
  TEST_CHECK(store.load(model) && model.get(theme) == Value{""});
  TEST_CHECK(model.get(qt) == Value{""});
  // Account edits use the private IPC, not the scalar reset path. The server seeded two discovered folders.
  namespace ipc = desktop::ipc;
  namespace wire = ipc::calendar;
  using Json = nlohmann::json;
  const auto deadline = [] { return std::chrono::steady_clock::now() + std::chrono::seconds(2); };
  const auto snapshot = [&] { return ipc::calendarAccounts(socket, deadline()).value(); };
  const auto update = [&](bool create, Json fields) {
    auto reply = ipc::calendarSave(
        socket,
        {{wire::id, "schema_local"},
         {wire::create, create},
         {wire::revision, snapshot().at(wire::revision)},
         {wire::connect, false},
         {wire::fields, std::move(fields)}},
        deadline()
    );
    TEST_CHECK(reply && reply->at(wire::result) == wire::success);
  };
  update(true, {{wire::type, wire::vdir}, {wire::path, (dir / "vdir").string()}});
  TEST_CHECK(store.load(model) && model.get("calendar.enabled") == Value{true});
  update(false, {{wire::name, "Meetings"}, {wire::calendars, {"work"}}});
  TEST_CHECK(model.set(setting("calendar.refresh_minutes"), 240));
  TEST_CHECK(model.set(setting("calendar.reminders.enabled"), false));
  TEST_CHECK(!model.isVisible(setting("calendar.reminders.default_lead_minutes")));
  save();
  TEST_CHECK(store.load(model) && model.get("calendar.refresh_minutes") == Value{240});
  TEST_CHECK(model.resetPage("calendar"));
  save();
  TEST_CHECK(model.isVisible(setting("calendar.reminders.default_lead_minutes")));
  const auto paused = snapshot();
  TEST_CHECK(paused.at(wire::enabled) == false);
  const auto& account = paused.at(wire::accounts).front();
  TEST_CHECK(account.at(wire::name) == "Meetings" && account.at(wire::calendars) == Json::array({"work"}));
  TEST_CHECK(account.at(wire::sources).at(0).at(wire::selected) == true);
  TEST_CHECK(account.at(wire::sources).at(1).at(wire::selected) == false);
  const auto removed =
      ipc::calendarRemove(socket, "schema_local", paused.at(wire::revision).get<std::string>(), deadline());
  TEST_CHECK(removed && removed->at(wire::result) == wire::success);
  TEST_CHECK(store.load(model));

  for (const std::string layout : {"simple", "startmenu", "full"}) {
    TEST_CHECK(model.set(setting("shell.launcher.layout"), layout));
    save();
    TEST_CHECK(store.load(model) && model.get("shell.launcher.layout") == Value{layout});
    TEST_CHECK(model.isVisible(setting("shell.launcher.default_view")) == (layout == "full"));
    TEST_CHECK(model.isVisible(setting("shell.launcher.categories")) == (layout == "simple"));
    TEST_CHECK(model.isVisible(setting("shell.launcher.width")) == (layout != "simple"));
  }
  TEST_CHECK(model.resetPage("launcher"));
  save();
  TEST_CHECK(!store.read()->overrides.contains("shell") || !store.read()->overrides.at("shell").contains("launcher"));

  TEST_CHECK(model.get("bluetooth.preferred_adapter") == Value{""});
  TEST_CHECK(model.set(setting("bluetooth.preferred_adapter"), std::string("20:21:22:23:24:25")));
  save();
  TEST_CHECK(store.load(model) && model.get("bluetooth.preferred_adapter") == Value{"20:21:22:23:24:25"});
  TEST_CHECK(model.resetPage("bluetooth"));
  save();
  TEST_CHECK(store.load(model) && model.get("bluetooth.preferred_adapter") == Value{""});

  TEST_CHECK(model.get("shell.recording.container") == Value{"mp4"});
  TEST_CHECK(model.get("shell.recording.replay_duration") == Value{30});
  TEST_CHECK(model.get("shell.recording.copy_to_clipboard") == Value{false});
  TEST_CHECK(model.get("shell.recording.filename_pattern") == Value{""});
  TEST_CHECK(model.get("shell.recording.replay_filename_pattern") == Value{""});
  TEST_CHECK(model.set(setting("shell.recording.copy_to_clipboard"), true));
  TEST_CHECK(model.set(setting("shell.recording.filename_pattern"), std::string("Talk %F")));
  TEST_CHECK(model.set(setting("shell.recording.replay_filename_pattern"), std::string("Clip %T")));
  TEST_CHECK(model.set(setting("shell.recording.replay_duration"), 45));
  TEST_CHECK(model.set(setting("shell.recording.container"), std::string("mkv")));
  TEST_CHECK(model.set(setting("shell.recording.video_codec"), std::string("vp8")));
  save();
  TEST_CHECK(store.load(model) && model.get("shell.recording.container") == Value{"mkv"});
  TEST_CHECK(model.get("shell.recording.replay_duration") == Value{45});
  TEST_CHECK(model.get("shell.recording.copy_to_clipboard") == Value{true});
  TEST_CHECK(model.get("shell.recording.filename_pattern") == Value{"Talk %F"});
  TEST_CHECK(model.get("shell.recording.replay_filename_pattern") == Value{"Clip %T"});
  TEST_CHECK(model.set(setting("shell.recording.container"), std::string("mp4")));
  save();
  TEST_CHECK(store.load(model) && model.get("shell.recording.container") == Value{"mp4"});
  TEST_CHECK(model.get("shell.recording.video_codec") == Value{"vp8"});
  TEST_CHECK(model.get("shell.recording.record_desktop_audio") == Value{true});
  TEST_CHECK(model.get("shell.recording.record_microphone") == Value{false});
  TEST_CHECK(!model.isVisible(setting("shell.recording.microphone_device")));
  TEST_CHECK(model.set(setting("shell.recording.video_codec"), std::string("av1")));
  TEST_CHECK(model.set(setting("shell.recording.encoder"), std::string("cpu")));
  TEST_CHECK(model.set(setting("shell.recording.audio_bitrate"), 192));
  TEST_CHECK(model.set(setting("shell.recording.record_desktop_audio"), false));
  TEST_CHECK(model.set(setting("shell.recording.microphone_device"), std::string("alsa_input.usb-Test.analog-stereo")));
  save();
  TEST_CHECK(store.load(model));
  TEST_CHECK(!model.isVisible(setting("shell.recording.video_codec")));
  TEST_CHECK(!model.isVisible(setting("shell.recording.audio_codec")));
  TEST_CHECK(!model.isVisible(setting("shell.recording.audio_bitrate")));
  TEST_CHECK(model.set(setting("shell.recording.encoder"), std::string("gpu")));
  TEST_CHECK(model.set(setting("shell.recording.record_microphone"), true));
  TEST_CHECK(model.isVisible(setting("shell.recording.microphone_device")));
  TEST_CHECK(model.get("shell.recording.microphone_device") == Value{"alsa_input.usb-Test.analog-stereo"});
  TEST_CHECK(model.isVisible(setting("shell.recording.video_codec")));
  TEST_CHECK(model.isVisible(setting("shell.recording.audio_codec")));
  TEST_CHECK(model.isVisible(setting("shell.recording.audio_bitrate")));
  TEST_CHECK(model.get("shell.recording.video_codec") == Value{"av1"});
  TEST_CHECK(model.get("shell.recording.audio_bitrate") == Value{192});
  TEST_CHECK(model.set(setting("shell.recording.record_desktop_audio"), true));
  save();
  TEST_CHECK(store.load(model) && model.get("shell.recording.record_microphone") == Value{true});
  TEST_CHECK(model.resetPage(ipc::recording::page));
  save();
  TEST_CHECK(!store.read()->overrides.contains("shell") || !store.read()->overrides.at("shell").contains("recording"));

  // Returning to a built-in default leaves nothing to reset, before and after a reload.
  for (const auto& [id, value] : Values{
           {"shell.launcher.compact", true},
           {"shell.launcher.width", 800},
           {"shell.icon_theme", std::string("Removed icon theme")}
       }) {
    const auto& field = setting(id);
    TEST_CHECK(model.set(field, value));
    save();
    TEST_CHECK(model.changed(field) && store.load(model) && model.changed(field));
    TEST_CHECK(model.set(field, field.initial));
    save();
    TEST_CHECK(!model.changed(field) && model.get(field) == field.initial);
    TEST_CHECK(store.load(model) && !model.changed(field) && model.get(field) == field.initial);
  }

  // The first sparse edit must leave the implicit layout intact.
  TEST_CHECK(model.bars().size() == 2 && model.surfaceProfile().name == "default");
  const auto initialStart = model.get("bar.start");
  TEST_CHECK(model.set(setting("bar.thickness"), 40));
  save();
  TEST_CHECK(model.get("bar.start") == initialStart);
  TEST_CHECK(store.read()->overrides.at("bar") == nlohmann::json::parse(R"({"default":{"thickness":40}})"));
  model.selectBar(1);
  TEST_CHECK(model.surfaceProfile().name == "bottom" && model.get("bar.position") == Value{"Bottom"});
  TEST_CHECK(model.get("bar.thickness") == Value{56} && model.get("bar.fit_content") == Value{true});
  TEST_CHECK((model.get("bar.center") == Value{StringList{"launcher", "dock"}}));
  model.setMonitors({{.name = "DP-1"}, {.name = "DP-2"}});
  model.selectMonitorScope("DP-2");
  TEST_CHECK(!model.barsPending() && store.load(model) && model.monitorScope() == "DP-2");
  TEST_CHECK(model.inherited(setting("bar.fit_content")) && model.set(setting("bar.fit_content"), false));
  save();
  TEST_CHECK(model.monitorScope() == "DP-2" && model.get("bar.fit_content") == Value{false});
  TEST_CHECK(
      store.read()->overrides.at("bar").at("bottom").at("monitor").at("DP-2")
      == nlohmann::json::parse(R"({"match":"DP-2","fit_content":false})")
  );
  model.resetField(setting("bar.fit_content"));
  save();
  TEST_CHECK(model.inherited(setting("bar.fit_content")) && model.get("bar.fit_content") == Value{true});
  model.removeMonitorOverride();
  TEST_CHECK(model.set(setting("bar.thickness"), 50));
  save();
  TEST_CHECK(model.resetPage("bars"));
  save();
  TEST_CHECK(model.get("bar.thickness") == Value{56} && model.get("bar.position") == Value{"Bottom"});
  TEST_CHECK(model.resetPage("bars") && !model.barsPending());
  TEST_CHECK(model.get("bar.fit_content") == Value{true} && model.get("bar.thickness") == Value{56});

  const auto recorder = model.addWidget(ipc::recording::widgetType);
  const auto replay = model.addWidget(ipc::recording::replayWidgetType);
  TEST_CHECK(model.set(setting("bar.end"), StringList{recorder, replay}));
  model.selectWidget(recorder);
  TEST_CHECK(model.set(setting("widget.screen_recorder.show_tooltip"), false));
  TEST_CHECK(model.get("widget.screen_recorder.hide_inactive") == Value{false});
  TEST_CHECK(model.set(setting("widget.screen_recorder.hide_inactive"), true));
  model.selectWidget(replay);
  TEST_CHECK(model.get("widget.instant_replay.hide_inactive") == Value{false});
  TEST_CHECK(model.set(setting("widget.instant_replay.hide_inactive"), true));
  save();
  TEST_CHECK(store.load(model) && model.get("bar.end") == (Value{StringList{recorder, replay}}));
  TEST_CHECK(model.widgetType(recorder) == ipc::recording::widgetType);
  TEST_CHECK(model.widgetType(replay) == ipc::recording::replayWidgetType);
  TEST_CHECK(model.get("widget.instant_replay.hide_inactive") == Value{true});
  model.selectWidget(recorder);
  TEST_CHECK(model.get("widget.screen_recorder.hide_inactive") == Value{true});
  TEST_CHECK(model.get("widget.screen_recorder.show_tooltip") == Value{false});
  {
    const auto background = setting("widget.screen_recorder.background");
    TEST_CHECK(model.isVisible(background) && model.set(background, true));
    TEST_CHECK(model.groupWidgets("bar.end", {0}));
    save();
    TEST_CHECK(store.load(model) && !model.isVisible(background));
    TEST_CHECK(model.ungroup("bar.end", 0));
    TEST_CHECK(model.isVisible(background) && model.get(background) == Value{true});
    TEST_CHECK(model.groupWidgets("bar.end", {0, 1}));
    save();
    const auto token = std::get<StringList>(model.get("bar.end")).at(0);
    TEST_CHECK(model.group(token) && model.group(token)->towardStart);
    TEST_CHECK(model.selectedWidget() == recorder && !std::get<bool>(model.get("widget.screen_recorder.show_tooltip")));
    auto* group = model.editGroup(token);
    TEST_CHECK(group && !group->spacing);
    group->accordion = true;
    group->backgroundEnabled = false;
    group->fill = "primary";
    group->foreground = "on_primary";
    group->border = "outline_variant";
    group->borderWidth = 1.5;
    group->opacity = .75;
    group->radius = 10;
    group->padding = 4;
    group->spacing = 0;
    const auto expected = *group;
    save();
    TEST_CHECK(store.load(model) && model.group(token) && *model.group(token) == expected);
    model.selectMonitorScope("DP-2");
    auto* local = model.editGroup(token);
    TEST_CHECK(local);
    local->spacing.reset();
    local->towardStart = false;
    save();
    TEST_CHECK(model.group(token) && !model.group(token)->spacing && !model.group(token)->towardStart);
    TEST_CHECK(model.resetPage("bars"));
    save();
    TEST_CHECK(model.group(token) && *model.group(token) == expected);
    model.removeMonitorOverride();
    TEST_CHECK(model.ungroup("bar.end", 0));
    save();
    TEST_CHECK(!model.group(token) && model.get("bar.end") == (Value{StringList{recorder, replay}}));
  }
  {
    const auto* const type = ipc::recording::widgetType;
    const auto lower = model.addWidget(type);
    const auto higher = model.addWidget(type);
    const auto& end = setting("bar.end");
    TEST_CHECK(model.set(end, StringList{recorder, replay, lower, higher}));
    model.selectWidget(lower);
    TEST_CHECK(model.set(setting("widget.screen_recorder.show_tooltip"), false));
    save();
    model.selectMonitorScope("DP-1");
    const auto& enabled = setting("widget.screen_recorder.enabled");
    TEST_CHECK(model.set(enabled, false));
    save();
    TEST_CHECK(store.load(model) && model.get(enabled) == Value{false});
    TEST_CHECK(model.get("widget.screen_recorder.show_tooltip") == Value{false});
    TEST_CHECK(
        store.read()->overrides.at("bar").at("bottom").at("monitor").at("DP-1").at("widget").at(lower)
        == Json({{"enabled", false}})
    );
    model.selectMonitorScope("");
    TEST_CHECK(model.get(enabled) == Value{true});
    for (int i = 0; i < 2; ++i) {
      TEST_CHECK(model.set(end, StringList{recorder, replay, higher}));
      save();
      TEST_CHECK(store.load(model));
      const auto state = store.read();
      TEST_CHECK(state && !state->overrides.at("widget").contains(lower));
      TEST_CHECK(!state->overrides.contains(Json::json_pointer("/bar/bottom/monitor/DP-1")));
      TEST_CHECK(model.widgetType(higher) == type);
      if (i == 1) {
        TEST_CHECK(
            ipc::configOverrides(
                socket, {{"widget." + lower, {{"type", type}, {"show_tooltip", false}}}}, Json::array(), false,
                deadline()
            )
        );
        TEST_CHECK(store.load(model));
      }
      TEST_CHECK(model.addWidget(type) == lower);
      TEST_CHECK(model.set(end, StringList{recorder, replay, lower, higher}));
      save();
      TEST_CHECK(store.read()->overrides.at("widget").at(lower) == Json({{"type", type}}));
    }
  }
  TEST_CHECK(model.resetPage("bars"));
  save();

  model.selectWidget("dock");
  const auto checkEffects = [&](bool visible) {
    save();
    TEST_CHECK(model.isVisible(setting("widget.dock.magnification_scale")) == visible);
    TEST_CHECK(model.isVisible(setting("widget.dock.icon_shadow")) == visible);
  };
  const auto& thickness = setting("bar.thickness");
  TEST_CHECK(model.set(thickness, 47));
  checkEffects(false);
  TEST_CHECK(model.set(thickness, 48));
  checkEffects(true);
  TEST_CHECK(model.set(setting("widget.dock.group_by_workspace"), true));
  checkEffects(false);
  TEST_CHECK(model.set(setting("widget.dock.show_running"), false));
  checkEffects(true);
  TEST_CHECK(model.set(setting("widget.dock.group_by_workspace"), false) && model.set(thickness, 64));
  checkEffects(true);
  model.selectMonitorScope("DP-1");
  TEST_CHECK(model.isVisible(setting("widget.dock.magnification_scale")));
  TEST_CHECK(model.set(thickness, 34));
  checkEffects(false);
  model.selectMonitorScope("");
  checkEffects(true);
  TEST_CHECK(
      model.set(setting("widget.dock.background"), true) && model.set(setting("bar.widget_background.thickness"), 75)
  );
  checkEffects(true);
  TEST_CHECK(model.resetPage("bars"));
  save();
  model.selectBar(1);
  model.selectWidget("dock");
  const auto& pins = setting("widget.dock.pinned");
  TEST_CHECK(model.set(pins, StringList{"org.example.Editor"}));
  TEST_CHECK(model.set(setting("widget.dock.appearance"), std::string("magnified")));
  TEST_CHECK(model.set(setting("widget.dock.magnification_scale"), 155));
  TEST_CHECK(model.set(setting("widget.dock.workspace_label"), std::string("id")));
  TEST_CHECK(model.set(setting("widget.dock.workspace_group_content"), std::string("count")));
  save();
  TEST_CHECK(store.read()->overrides.at("widget").at("dock").at("magnification_scale") == 1.55);
  TEST_CHECK(store.load(model) && model.get("widget.dock.magnification_scale") == Value{155});
  TEST_CHECK(model.get("widget.dock.workspace_label") == Value{"id"});
  TEST_CHECK(model.get("widget.dock.workspace_group_content") == Value{"count"});
  const auto other = model.addWidget("dock");
  TEST_CHECK(other == "dock_2");
  TEST_CHECK(model.set(setting("bar.end"), StringList{other}));
  model.selectWidget(other);
  TEST_CHECK(model.set(pins, StringList{"org.example.Terminal"}));
  save();
  TEST_CHECK(model.widgetType(other) == "dock" && model.get(pins) == Value{StringList{"org.example.Terminal"}});
  model.selectWidget("dock");
  TEST_CHECK(model.get(pins) == Value{StringList{"org.example.Editor"}});
  TEST_CHECK(model.resetPage("bars"));
  save();

  // Adding a bar must retain both implicit bars, including after a reload.
  TEST_CHECK(model.addBar("side"));
  TEST_CHECK(model.set(setting("bar.position"), std::string("Left")));
  TEST_CHECK(model.set(setting("bar.margin_ends"), std::string("12%")));
  TEST_CHECK(model.set(setting("bar.auto_hide_mode"), std::string("Smart")));
  TEST_CHECK(model.get("bar.layer") == Value{"Never"});
  TEST_CHECK(model.set(setting("bar.layer"), std::string("With panels")));
  TEST_CHECK(model.set(setting("shell.material.background_opacity"), 61));
  TEST_CHECK(model.set(setting("shell.material.outline_width"), 15));
  TEST_CHECK(model.set(setting("shell.screen_frame.thickness"), 8));
  TEST_CHECK(model.set(setting("bar.widget_background.enabled"), true));
  TEST_CHECK(model.set(setting("bar.widget_background.color"), std::string("primary")));
  TEST_CHECK(model.set(setting("bar.widget_background.border_color"), std::string("outline_variant")));
  TEST_CHECK(model.set(setting("bar.widget_background.border_width"), 150));
  TEST_CHECK(model.set(setting("bar.widget_background.radius"), std::optional<int>{8}));
  TEST_CHECK(model.set(setting("bar.radius"), 18));
  save();
  TEST_CHECK(store.load(model) && model.bars().size() == 3 && model.selectedBar() == 2);
  const auto savedLayout = store.read();
  TEST_CHECK(savedLayout);
  const auto& side = savedLayout->effective.at("bar").at("side");
  TEST_CHECK(side.at("position") == "left" && side.at("margin_ends") == "12%");
  TEST_CHECK(side.at("smart_auto_hide") == true && side.at("auto_hide") == false);
  TEST_CHECK(side.at("layer") == "auto" && model.get("bar.layer") == Value{"With panels"});
  TEST_CHECK(
      !side.contains("background_opacity") && !side.contains("border_width") && !side.contains("frame_thickness")
  );
  const auto& shell = savedLayout->overrides.at("shell");
  TEST_NEAR(shell.at("material").at("background_opacity").get<double>(), 0.61, 0.0001);
  TEST_CHECK(shell.at("material").at("outline_width") == 1.5 && shell.at("screen_frame").at("thickness") == 8);
  TEST_CHECK(model.get("shell.material.background_opacity") == Value{61});
  TEST_CHECK(model.get("shell.material.outline_width") == Value{15});
  TEST_CHECK(model.get("shell.screen_frame.thickness") == Value{8});
  TEST_CHECK(model.get("bar.radius") == Value{18});
  TEST_CHECK(model.get("bar.widget_background.color") == Value{"primary"});
  TEST_CHECK(side.at("widget_background").at("border_width") == 1.5);
  TEST_CHECK(model.get("bar.widget_background.radius") == Value{std::optional<int>{8}});
  model.selectMonitorScope("DP-1");
  TEST_CHECK(model.set(setting("bar.auto_hide_mode"), std::string("On")));
  TEST_CHECK(model.set(setting("bar.layer"), std::string("Always")));
  TEST_CHECK(model.set(setting("bar.margin_ends"), std::string("24px")));
  TEST_CHECK(model.set(setting("bar.font.weight"), 700));
  TEST_CHECK(model.set(setting("bar.font.italic"), true));
  save();
  TEST_CHECK(model.inherited(setting("bar.position")) && model.get("bar.position") == Value{"Left"});
  TEST_CHECK(model.get("bar.auto_hide_mode") == Value{"On"} && model.get("bar.font.weight") == Value{700});
  TEST_CHECK(model.get("bar.font.italic") == Value{true});
  TEST_CHECK(store.read()->overrides.at("bar").at("side").at("monitor").at("DP-1").at("margin_ends") == 24);
  TEST_CHECK(store.read()->overrides.at("bar").at("side").at("monitor").at("DP-1").at("layer") == "overlay");
  TEST_CHECK(model.get("bar.layer") == Value{"Always"});
  model.resetField(setting("bar.auto_hide_mode"));
  save();
  TEST_CHECK(model.get("bar.auto_hide_mode") == Value{"Smart"} && model.inherited(setting("bar.auto_hide_mode")));
  TEST_CHECK(model.resetPage("bars"));
  save();
  TEST_CHECK(model.monitorScope() == "DP-1" && model.get("bar.margin_ends") == Value{"12%"});
  model.removeMonitorOverride();
  TEST_CHECK(model.moveWidget("bar.center", 0, "bar.start", 0));
  const auto clock = model.addWidget("clock");
  TEST_CHECK(model.set(setting("bar.center"), StringList{clock}));
  save();
  TEST_CHECK(model.get("bar.center") == Value{StringList{clock}} && model.widgetType(clock) == "clock");
  TEST_CHECK(std::get<StringList>(model.get("bar.start")).front() == "clock");
  model.selectWidget(clock);
  TEST_CHECK(model.get("widget.clock.background") == Value{true});
  // An unset widget italic follows the bar; an explicit false stays an override of it.
  TEST_CHECK(model.set(setting("bar.font.italic"), true));
  TEST_CHECK(model.get("widget.clock.font.italic") == Value{true});
  TEST_CHECK(model.set(setting("widget.clock.font.italic"), false));
  TEST_CHECK(model.set(setting("widget.clock.timezone"), std::string("Europe/Berlin")));
  // The widget default, but not the bar's value, so it has to be stored.
  TEST_CHECK(model.set(setting("bar.font.weight"), 700));
  TEST_CHECK(model.set(setting("widget.clock.font.weight"), 500));
  TEST_CHECK(model.set(setting("widget.clock.scale"), 125));
  save();
  TEST_CHECK(store.load(model) && model.selectedWidget() == clock);
  TEST_CHECK(model.get("widget.clock.timezone") == Value{"Europe/Berlin"});
  TEST_CHECK(model.get("widget.clock.font.weight") == Value{500});
  TEST_CHECK(model.get("bar.font.italic") == Value{true} && model.get("widget.clock.font.italic") == Value{false});
  TEST_CHECK(store.read()->overrides.at("widget").at(clock).at("font").at("italic") == false);
  TEST_CHECK(store.read()->overrides.at("widget").at(clock).at("scale") == 1.25);
  model.selectMonitorScope("DP-1");
  TEST_CHECK(model.set(setting("widget.clock.font.weight"), 600));
  TEST_CHECK(model.set(setting("widget.clock.background"), false));
  TEST_CHECK(model.setMouseAction("left", "none"));
  save();
  TEST_CHECK(store.load(model) && model.get("widget.clock.font.weight") == Value{600});
  TEST_CHECK(model.get("widget.clock.scale") == Value{125} && model.mouseBinding("left").custom == "none");
  TEST_CHECK(
      store.read()->overrides.at("bar").at("side").at("monitor").at("DP-1").at("widget").at(clock)
      == Json::parse(R"({"font":{"weight":600},"background":false,"actions":{"left":"none"}})")
  );
  model.resetWidget();
  save();
  TEST_CHECK(model.get("widget.clock.font.weight") == Value{500} && model.mouseBinding("left").custom.empty());
  TEST_CHECK(!store.read()->overrides.contains(Json::json_pointer("/bar/side/monitor/DP-1")));
  model.selectMonitorScope("");
  model.resetWidget();
  save();
  TEST_CHECK(model.widgetType(clock) == "clock" && model.get("widget.clock.timezone") == Value{""});
  TEST_CHECK(model.renameBar("left") && model.moveBar(-2));
  save();
  TEST_CHECK(model.selectedBar() == 0 && model.get("bar.position") == Value{"Left"});
  TEST_CHECK(model.resetPage("bars"));
  save();
  TEST_CHECK(model.bars().size() == 3 && model.surfaceProfile().name == "left");
  TEST_CHECK(model.get("bar.position") == Value{"Top"} && model.changedCount("bars") == 0);
  TEST_CHECK(store.read()->overrides.at("shell") == shell);
  const auto inheritedLeft = std::get<StringList>(model.get("control_center.home_left"));
  const auto inheritedRight = std::get<StringList>(model.get("control_center.home_right"));
  auto leftControls = inheritedLeft, rightControls = inheritedRight;
  TEST_CHECK(std::erase(rightControls, "volume") == 1);
  leftControls.emplace_back("volume");
  rightControls.emplace_back("tile:media");
  TEST_CHECK(std::erase(rightControls, "tile:recorder") == 1);
  rightControls.emplace_back("tile:wallpaper");
  rightControls.emplace_back("tile:replay");
  TEST_CHECK(model.setHomeLayout(leftControls, rightControls));
  save();
  TEST_CHECK(store.load(model));
  TEST_CHECK(std::get<StringList>(model.get("control_center.home_left")) == leftControls);
  TEST_CHECK(std::get<StringList>(model.get("control_center.home_right")) == rightControls);
  TEST_CHECK(model.resetPage("control-center"));
  save();
  TEST_CHECK(std::get<StringList>(model.get("control_center.home_left")) == inheritedLeft);
  TEST_CHECK(std::get<StringList>(model.get("control_center.home_right")) == inheritedRight);
  TEST_CHECK(model.get("shell.material.background_opacity") == Value{61});
  TEST_CHECK(model.resetPage("shared-appearance"));
  save();
  TEST_CHECK(model.get("shell.material.background_opacity") == Value{100});
  TEST_CHECK(model.get("shell.material.outline_width") == Value{0});
  TEST_CHECK(model.get("shell.screen_frame.thickness") == Value{8});
  TEST_CHECK(model.resetPage("screen-frame"));
  save();
  TEST_CHECK(model.get("shell.screen_frame.thickness") == Value{0});
  TEST_CHECK(model.get("bar.position") == Value{"Top"});
  TEST_CHECK(model.deleteBar());
  save();
  TEST_CHECK(model.bars().size() == 2 && model.surfaceProfile().name == "bottom");
  TEST_CHECK(model.renameBar("favorites"));
  save();
  TEST_CHECK(model.surfaceProfile().name == "favorites" && model.get("bar.position") == Value{"Bottom"});
  TEST_CHECK(model.get("bar.fit_content") == Value{true} && model.get("bar.thickness") == Value{56});
  TEST_CHECK((model.get("bar.center") == Value{StringList{"launcher", "dock"}}));
  TEST_CHECK(model.deleteBar());
  save();
  TEST_CHECK(store.load(model) && model.bars().size() == 1 && model.surfaceProfile().name == "default");
  TEST_CHECK(store.read()->overrides.at("bar").at("order") == nlohmann::json::array({"default"}));
  TEST_CHECK(model.resetPage("bars"));
  save();
  TEST_CHECK(model.bars().size() == 1 && model.get("bar.thickness") == Value{34});
  TEST_CHECK(model.get("bar.start") == initialStart);

  TEST_CHECK(model.set(setting("shell.panel.transparency_mode"), std::string("Glass")));
  save();
  TEST_CHECK(store.read()->effective.at("shell").at("panel").at("transparency_mode") == "glass");

  // Exercise bounds and choices in batches, checking the daemon's effective values after normalization.
  for (std::size_t pass = 0;; ++pass) {
    Values expected;
    for (const auto& field : settings()) {
      if (field.storage != Storage::Desktop) {
        continue;
      }
      Value value;
      if (std::holds_alternative<StringList>(field.initial)) {
        if (!field.choices.empty()) {
          if (pass >= field.choices.size()) {
            continue;
          }
          value = StringList{field.choices[pass]};
        } else if (pass >= 2) {
          continue;
        } else if (field.page == "keybinds") {
          value = pass ? field.initial : Value{StringList{"Ctrl+F8"}};
        } else if (field.id == "plugins.source") {
          value = pass ? model.pluginSources : StringList{};
        } else if (field.id == "plugins.enabled") {
          value = pass ? StringList{} : StringList{"author/plugin"};
        } else if (field.id == "control_center.home_right") {
          value = pass ? StringList{} : StringList{"volume"};
        } else {
          value = pass ? StringList{} : StringList{"sample"};
        }
      } else if (!field.choices.empty()) {
        if (pass >= field.choices.size()) {
          continue;
        }
        value = field.choices[pass];
      } else if (pass >= 2) {
        continue;
      } else if (std::holds_alternative<bool>(field.initial)) {
        value = pass == 0;
      } else if (std::holds_alternative<int>(field.initial)) {
        value = pass == 0 ? field.minimum : field.maximum;
      } else if (field.control == Control::Color) {
        value = pass ? std::string("#505050") : std::string("#ABCDEF");
      } else if (field.path != PathKind::None) {
        value = pass ? std::string{} : std::string("/tmp/example");
      } else if (field.id == "calendar.reminders.all_day_digest_time") {
        value = pass ? std::string{} : std::string("07:45");
      } else if (field.id == "location.sunrise" || field.id == "location.sunset") {
        value = pass ? std::string("09:00") : std::string("18:30");
      } else {
        value = pass == 0 ? std::string("Sans") : std::string{};
      }
      if (!model.set(field, value)) {
        std::println(stderr, "Cannot set {}", field.id);
        TEST_CHECK(false);
      }
      expected.emplace(field.id, std::move(value));
    }
    if (expected.empty()) {
      break;
    }
    auto saved = store.save(model);
    if (!saved) {
      std::println(stderr, "{}", saved.error());
    }
    TEST_CHECK(saved);
    Model reopened;
    TEST_CHECK(store.load(reopened));
    bool matched = true;
    for (const auto& [key, value] : expected) {
      if (reopened.get(key) != value) {
        matched = false;
        std::println(stderr, "Desktop schema mismatch: {} (pass {})", key, pass);
      }
    }
    TEST_CHECK(matched);
  }
}
