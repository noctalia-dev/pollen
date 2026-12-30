#include "app/shell_identity.h"
#include "config/config_service.h"
#include "core/deferred_call.h"
#include "icons/desktop_entry.h"
#include "icons/freedesktop_key_file.h"
#include "net/http_client.h"
#include "pollen-desktop-ipc/qt_json.h"
#include "system/desktop_entry_launch.h"
#include "test_check.h"
#include "theme/builtin_palettes.h"
#include "theme/generator/palette_generator.h"
#include "theme/qt_color_scheme.h"
#include "theme/qt_environment.h"
#include "theme/qt_widget_style.h"
#include "theme/template_apply_service.h"
#include "theme/template_reload.h"

#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <sdbus-c++/sdbus-c++.h>
#include <string>
#include <sys/prctl.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {
  using namespace std::chrono_literals;
  namespace fs = std::filesystem;
  using namespace pollen::desktop::theme;

  std::string read(const fs::path& path) {
    std::ifstream in(path);
    std::string content;
    std::getline(in, content);
    return content;
  }

  void testQtWidgetStyles(const fs::path& root) {
    const auto user = root / "kstyle/themes";
    const auto system = root / "system/kstyle/themes";
    fs::create_directories(user);
    fs::create_directories(system);
    std::ofstream(user / "first.themerc") << "[Misc]\nName=Local theme\n[KDE]\nWidgetStyle=Darkly\n";
    std::ofstream(system / "second.themerc") << "[Misc]\nName=Shadowed\n[KDE]\nWidgetStyle=darkly\n";
    std::ofstream(system / "breeze.themerc") << "[KDE]\nWidgetStyle=Breeze\n";
    std::ofstream(system / "missing.themerc") << "[Misc]\nName=Missing key\n";
    std::ofstream(system / "invalid.themerc") << "[KDE]\nWidgetStyle=../invalid\n";
    std::ofstream(system / "hidden.themerc") << "[Misc]\nHidden=true\n[KDE]\nWidgetStyle=Hidden\n";
    std::ofstream(system / "other.colors") << "[KDE]\nWidgetStyle=Palette\n";

    ConfigService config;
    QtColorScheme qt(config);
    const auto catalog = qt.catalog();
    TEST_CHECK(catalog.widgetStyles.size() == 3 && catalog.widgetStyles.at("Darkly") == "Local theme");
    TEST_CHECK(catalog.widgetStyles.at("Breeze") == "Breeze" && catalog.widgetStyles.at("Fusion") == "Fusion");
    TEST_CHECK(catalog.styleOverride.empty() && qtLaunchEnvironment().empty());
    auto reply = nlohmann::json(catalog);
    using pollen::desktop::ipc::qt::Catalog;
    TEST_CHECK(reply.get<Catalog>() == catalog);
    reply.erase("widgetStyles");
    reply.erase("styleOverride");
    TEST_CHECK(reply.get<Catalog>().widgetStyles.empty());

    // Widget style applies independently of the platform theme and palette.
    setenv("QT_QPA_PLATFORMTHEME", "gtk3", 1);
    applyQtWidgetStyle("darkly");
    const auto env = qtLaunchEnvironment();
    TEST_CHECK(env.size() == 1 && env.front().name == kQtStyleOverride && env.front().value == "Darkly");
    g_autoptr(GAppLaunchContext) context = g_app_launch_context_new();
    applyQtEnvironment(context);
    g_auto(GStrv) child = g_app_launch_context_get_environment(context);
    TEST_CHECK(g_strcmp0(g_environ_getenv(child, kQtStyleOverride), "Darkly") == 0);
    TEST_CHECK(g_strcmp0(g_environ_getenv(child, "QT_QPA_PLATFORMTHEME"), "gtk3") == 0);
    TEST_CHECK(!std::getenv(kQtStyleOverride) && !fs::exists(root / "kdeglobals"));
    setenv(kQtStyleOverride, "Custom", 1);
    TEST_CHECK(qt.catalog().styleOverride == "Custom" && qtLaunchEnvironment().empty());
    unsetenv(kQtStyleOverride);
    unsetenv("QT_QPA_PLATFORMTHEME");
    applyQtWidgetStyle("Unavailable");
    TEST_CHECK(qtLaunchEnvironment().empty());
    applyQtWidgetStyle("Fusion");
    TEST_CHECK(qtLaunchEnvironment().size() == 1);
    applyQtWidgetStyle("");
    TEST_CHECK(qtLaunchEnvironment().empty());
  }

  void testLiveQtColors(const fs::path& root) {
    auto bus = sdbus::createSessionBusConnection();
    unsigned updates = 0;
    unsigned iconUpdates = 0;
    unsigned fontUpdates = 0;
    unsigned portalUpdates = 0;
    std::string portalScheme;
    std::string sender;
    std::string iconSender;
    std::string fontSender;
    bus->addMatch("type='signal',interface='org.freedesktop.impl.portal.Settings'", [&](sdbus::Message msg) {
      TEST_CHECK(std::string_view(msg.getPath()) == "/org/freedesktop/portal/desktop");
      TEST_CHECK(std::string_view(msg.getMemberName()) == "SettingChanged");
      std::string group, key;
      sdbus::Variant value;
      msg >> group >> key >> value;
      TEST_CHECK(group == "org.kde.kdeglobals.General" && key == "ColorScheme");
      portalScheme = value.get<std::string>();
      ++portalUpdates;
    });
    bus->addMatch("type='signal',interface='org.kde.KDEPlatformTheme'", [&](const sdbus::Message& msg) {
      TEST_CHECK(fontSender == msg.getSender());
      fontSender.clear();
      TEST_CHECK(std::string_view(msg.getPath()) == "/KDEPlatformTheme");
      TEST_CHECK(std::string_view(msg.getMemberName()) == "refreshFonts");
      ++fontUpdates;
    });
    bus->addMatch("type='signal',interface='org.kde.kconfig.notify'", [&](sdbus::Message msg) {
      TEST_CHECK(sender.empty());
      TEST_CHECK(std::string_view(msg.getPath()) == "/kdeglobals");
      TEST_CHECK(std::string_view(msg.getMemberName()) == "ConfigChanged");
      std::map<std::string, std::vector<std::vector<std::uint8_t>>> changes;
      msg >> changes;
      if (changes.contains("Icons")) {
        TEST_CHECK(iconSender.empty() && changes.at("Icons").size() == 1);
        const auto& key = changes.at("Icons").front();
        TEST_CHECK(std::string(key.begin(), key.end()) == "Theme");
        iconSender = msg.getSender();
      }
      if (changes.contains("General")) {
        for (const auto& key : changes.at("General")) {
          const std::string name(key.begin(), key.end());
          if (name == "ColorScheme") {
            sender = msg.getSender();
          } else {
            TEST_CHECK(name == "font" || name == "fixed");
            fontSender = msg.getSender();
          }
        }
      }
    });
    bus->addMatch("type='signal',interface='org.kde.KIconLoader'", [&](sdbus::Message msg) {
      TEST_CHECK(iconSender == msg.getSender());
      TEST_CHECK(std::string_view(msg.getPath()) == "/KIconLoader");
      TEST_CHECK(std::string_view(msg.getMemberName()) == "iconChanged");
      std::int32_t group = -1;
      msg >> group;
      TEST_CHECK(group == static_cast<std::int32_t>(iconUpdates % 6));
      if (++iconUpdates % 6 == 0) {
        iconSender.clear();
      }
    });
    bus->addMatch("type='signal',interface='org.kde.KGlobalSettings'", [&](sdbus::Message msg) {
      TEST_CHECK(sender == msg.getSender());
      TEST_CHECK(std::string_view(msg.getPath()) == "/KGlobalSettings");
      TEST_CHECK(std::string_view(msg.getMemberName()) == "notifyChange");
      std::int32_t type = -1;
      std::int32_t arg = -1;
      msg >> type >> arg;
      TEST_CHECK(type == 0 && arg == 0);
      sender.clear();
      ++updates;
    });
    // Drain queued messages even for a no-op. The marker uses a different
    // connection, so it may arrive before the expected palette change.
    auto marker = sdbus::createObject(*bus, sdbus::ObjectPath{"/test"});
    bool received = false;
    bus->addMatch("type='signal',interface='org.pollen.Test'", [&](const sdbus::Message&) { received = true; });
    struct Expected {
      unsigned colors, fonts;
      unsigned icons = 0;
      unsigned fontOnly = 0;
    };
    const auto expectUpdates = [&](Expected expected) {
      const auto [count, fonts, icons, fontOnly] = expected;
      received = false;
      marker->emitSignal("Flush").onInterface("org.pollen.Test");
      const auto deadline = std::chrono::steady_clock::now() + 3s;
      while (!received
             || updates < count
             || iconUpdates < icons * 6
             || portalUpdates < count + fontOnly
             || fontUpdates < fonts) {
        TEST_CHECK(std::chrono::steady_clock::now() < deadline);
        if (!bus->processPendingEvent()) {
          std::this_thread::sleep_for(1ms);
        }
      }
      TEST_CHECK(updates == count && sender.empty());
      TEST_CHECK(iconUpdates == icons * 6 && iconSender.empty());
      TEST_CHECK(fontUpdates == fonts && fontSender.empty());
      TEST_CHECK(portalUpdates == count + fontOnly);
    };

    fs::create_directories(root / "color-schemes");
    const auto scheme = root / "color-schemes/pollen-theme.colors";
    const auto file = root / "kdeglobals";
    std::ofstream(scheme) << "[Colors:Window]\nBackgroundNormal=12,23,34\n";
    ConfigService config;
    QtColorScheme qt(config);
    qt.startPortal(*bus);
    qt.apply("pollen-theme");
    expectUpdates({1, 1});
    TEST_CHECK(portalScheme == "pollen-theme");
    qt.apply("pollen-theme"); // Unchanged on a config reload.
    expectUpdates({1, 1});
    std::ofstream(scheme) << "[Colors:Window]\nBackgroundNormal=34,45,56\n";
    qt.apply("pollen-theme"); // Same ID, new palette.
    expectUpdates({2, 1});
    TEST_CHECK(portalScheme == "pollen-theme");
    qt.apply("");
    TEST_CHECK(!fs::exists(file));
    expectUpdates({3, 2});
    TEST_CHECK(portalScheme.empty());
    std::ofstream(file) << "[General]\nColorScheme[$i]=Keep\n";
    qt.apply("pollen-theme");
    TEST_CHECK(qt.catalog().failed);
    expectUpdates({3, 2});
    fs::remove(file);
    qt.apply("pollen-theme");
    TEST_CHECK(!qt.catalog().failed);
    expectUpdates({4, 3});
    const auto plugins = root / "plugins";
    fs::create_directories(plugins / "platformthemes");
    std::ofstream(plugins / "platformthemes/KDEPlasmaPlatformTheme6.so");
    setenv("QT_PLUGIN_PATH", plugins.c_str(), 1);
    qt.apply("pollen-theme");
    expectUpdates({5, 4});
    qt.apply("pollen-theme");
    expectUpdates({5, 4});
    std::ofstream(scheme) << "[Colors:Window]\nBackgroundNormal=56,67,78\n";
    qt.apply("pollen-theme");
    expectUpdates({6, 4});
    fs::create_directories(root / "icons/First");
    std::ofstream(root / "icons/First/index.theme") << "[Icon Theme]\nName=First\n";
    TEST_CHECK(config.applyOverridesJson(nlohmann::json{{"shell.icon_theme", "First"}}, nullptr, false));
    qt.apply("pollen-theme");
    expectUpdates({6, 4, 1});
    qt.apply("pollen-theme");
    expectUpdates({6, 4, 1});
    std::ofstream(scheme) << "[Colors:Window]\nBackgroundNormal=78,89,90\n";
    qt.apply("pollen-theme");
    expectUpdates({7, 4, 1});
    TEST_CHECK(config.applyOverridesJson(nlohmann::json{{"shell.font.size", 12}}, nullptr, false));
    qt.apply("pollen-theme");
    expectUpdates({7, 5, 1, 1});
    const auto scoped = freedesktop::parseKeyFile(root / "pollen-qt/kdeglobals");
    TEST_CHECK(scoped && scoped->file.value("Icons", "Theme[$i]") == "First");
    qt.apply("");
    expectUpdates({8, 6, 2, 1});
    TEST_CHECK(!fs::exists(file) && !fs::exists(root / "pollen-qt/kdeglobals"));
  }

  void testQtColorSchemes(const fs::path& root, const fs::path& generator) {
    const auto schemes = root / "color-schemes";
    const auto system = root / "system/color-schemes";
    fs::create_directories(schemes);
    fs::create_directories(system);
    const auto writeScheme = [](const fs::path& path, const char* name) {
      std::ofstream(path)
          << "[General]\nName="
          << name
          << "\nColorScheme=Wrong\n[Colors:View]\nBackgroundNormal=12,23,34\n"
             "[Colors:Header][Inactive]\nBackgroundNormal=1,2,3\n[Icons]\nTheme=Ignore\n";
    };
    writeScheme(schemes / "NightSky.colors", "Night Sky");
    writeScheme(system / "NightSky.colors", "Shadowed");
    writeScheme(system / "Other.colors", "Other");
    std::ofstream(system / "Bad.colors") << "[General]\nName=No palette\n";
    std::ofstream(root / "kdeglobals") << "[Icons]\nTheme=Original\n";
    ConfigService config;
    QtColorScheme qt(config);
    const auto file = root / "kdeglobals";
    TEST_CHECK(qt.catalog().current.empty());
    std::ofstream(root / "system/kdeglobals") << "[General]\nColorScheme=Other\n";
    TEST_CHECK(qt.catalog().current == "Other");
    std::ofstream(root / "kdeglobals", std::ios::app) << "[General]\nColorScheme=NightSky\n";
    const auto available = qt.catalog();
    TEST_CHECK(available.schemes.size() == 2 && available.schemes.at("NightSky") == "Night Sky");
    TEST_CHECK(available.schemes.contains("Other") && qtLaunchEnvironment().empty());
    auto reply = nlohmann::json(available);
    using pollen::desktop::ipc::qt::Catalog;
    TEST_CHECK(reply.get<Catalog>().current == "NightSky");
    reply.erase("current");
    const auto previous = reply.get<Catalog>();
    TEST_CHECK(previous.current.empty() && previous.schemes == available.schemes);
    std::ofstream(root / "kdeglobals") << "[UiSettings]\nColorScheme=NightSky\n";
    TEST_CHECK(qt.catalog().current == "NightSky");
    std::ofstream(root / "kdeglobals") << "[Icons]\nTheme=Original\n";
    TEST_CHECK(qt.catalog().current == "Other");
    qt.apply("NightSky");
    TEST_CHECK(!qt.catalog().failed && qt.catalog().current == "NightSky");
    auto active = freedesktop::parseKeyFile(file);
    TEST_CHECK(active && active->file.value("UiSettings", "ColorScheme") == "NightSky");
    TEST_CHECK(active->file.value("General", "ColorScheme") == "NightSky");
    TEST_CHECK(active->file.value("Colors:Header][Inactive", "BackgroundNormal") == "1,2,3");
    TEST_CHECK(active->file.value("Icons", "Theme") == "Original");
    // Installing Plasma integration releases an earlier shared selection.
    const auto plugins = root / "qt/plugins";
    fs::create_directories(plugins / "platformthemes");
    std::ofstream(plugins / "platformthemes/KDEPlasmaPlatformTheme6.so");
    setenv("QT_PLUGIN_PATH", (":" + plugins.string()).c_str(), 1);
    QtColorScheme live(config);
    live.apply("NightSky");
    active = freedesktop::parseKeyFile(file);
    TEST_CHECK(active && !active->file.section("UiSettings"));
    TEST_CHECK(!active->file.section("General") && active->file.value("Icons", "Theme") == "Original");
    const auto scoped = root / "pollen-qt/kdeglobals";
    auto privateColors = freedesktop::parseKeyFile(scoped);
    TEST_CHECK(privateColors && privateColors->file.value("General", "ColorScheme[$i]") == "NightSky");
    TEST_CHECK(privateColors->file.value("Colors:Header][Inactive", "BackgroundNormal[$i]") == "1,2,3");
    TEST_CHECK(!privateColors->file.section("Icons") && !privateColors->file.section("UiSettings"));
    TEST_CHECK(live.catalog().current == "Other");
    g_autoptr(GAppLaunchContext) context = g_app_launch_context_new();
    applyQtEnvironment(context);
    g_auto(GStrv) child = g_app_launch_context_get_environment(context);
    const auto dirs = scoped.parent_path().string() + ":" + (root / "system").string();
    TEST_CHECK(g_strcmp0(g_environ_getenv(child, "XDG_CONFIG_DIRS"), dirs.c_str()) == 0);
    TEST_CHECK(g_strcmp0(std::getenv("XDG_CONFIG_DIRS"), (root / "system").c_str()) == 0);
    live.apply("");
    TEST_CHECK(!fs::exists(scoped) && qtLaunchEnvironment().empty());
    std::ofstream(file, std::ios::app) << "[UiSettings]\nColorScheme=Personal\n";
    live.apply("NightSky");
    active = freedesktop::parseKeyFile(file);
    TEST_CHECK(active && active->file.value("UiSettings", "ColorScheme") == "Personal");
    live.apply("");
    unsetenv("QT_PLUGIN_PATH");
    const auto systemPlugins = root / "prefix/lib/qt6/plugins";
    fs::create_directories(systemPlugins.parent_path());
    fs::rename(plugins, systemPlugins);
    std::ofstream(file) << "[Icons]\nTheme=Original\n";
    live.apply("NightSky");
    active = freedesktop::parseKeyFile(file);
    TEST_CHECK(active && !active->file.section("UiSettings") && fs::exists(scoped));
    live.apply("");
    fs::remove_all(systemPlugins);
    qt.apply("NightSky");
    applyQtWidgetStyle("Breeze");
    std::ofstream(
        root / "capture"
    ) << R"(echo "$QT_QPA_PLATFORMTHEME|$KDE_SESSION_VERSION|$QT_STYLE_OVERRIDE|$XDG_CONFIG_DIRS" > "$HOME/launched")";
    DesktopEntry entry;
    entry.exec = "sh " + (root / "capture").string();
    TEST_CHECK(desktop_entry_launch::launchEntry(entry));
    const auto until = std::chrono::steady_clock::now() + 5s;
    while (read(root / "launched").empty()) {
      TEST_CHECK(std::chrono::steady_clock::now() < until);
      std::this_thread::sleep_for(10ms);
    }
    TEST_CHECK(read(root / "launched") == "kde|6|Breeze|" + (root / "system").string());
    applyQtWidgetStyle("");
    TEST_CHECK(!std::getenv("QT_QPA_PLATFORMTHEME") && !std::getenv("KDE_SESSION_VERSION"));
    setenv("QT_QPA_PLATFORMTHEME", "gtk3", 1);
    TEST_CHECK(qt.catalog().overridden && qtLaunchEnvironment().empty());
    unsetenv("QT_QPA_PLATFORMTHEME");

    const auto render = [&](const char* mode) {
      TEST_CHECK(
          process::runSync(
              std::vector<std::string>{
                  generator.string(), "--builtin", "Pollen", "--apply-templates", "--builtin-id", "qt",
                  "--default-mode", mode
              }
          )
      );
      TEST_CHECK(qt.catalog().schemes.at("pollen-theme") == "Pollen");
      TEST_CHECK(!fs::exists(root / "qt6ct/colors/pollen-theme.conf"));
    };
    render("dark");
    active = freedesktop::parseKeyFile(file);
    TEST_CHECK(active && active->file.value("Colors:View", "BackgroundNormal") == "12,23,34");
    qt.apply("pollen-theme");
    const auto dark = freedesktop::parseKeyFile(file);
    TEST_CHECK(dark && dark->file.value("Colors:View", "BackgroundNormal"));
    render("light");
    qt.apply("pollen-theme");
    const auto light = freedesktop::parseKeyFile(file);
    TEST_CHECK(
        light
        && light->file.value("Colors:View", "BackgroundNormal") != dark->file.value("Colors:View", "BackgroundNormal")
    );
    qt.apply("../color-schemes/NightSky");
    TEST_CHECK(qt.catalog().current == "Other" && qtLaunchEnvironment().empty());
    qt.apply("Other");
    TEST_CHECK(fs::exists(file));
    qt.apply("");
    TEST_CHECK(qtLaunchEnvironment().empty());
    const auto original = freedesktop::parseKeyFile(root / "kdeglobals");
    TEST_CHECK(
        original && original->file.sectionNames().size() == 1 && original->file.value("Icons", "Theme") == "Original"
    );

    // Existing colors can be stale even when the scheme name matches. Merely opening
    // Settings must not publish the palette. Selecting the inherited name opts in.
    std::ofstream(
        file
    ) << "# keep\n[General]\nColorScheme=NightSky\nName=Personal\n[Colors:View]\nBackgroundNormal=4,5,6\n";
    qt.apply("");
    const auto background = [&] {
      const auto parsed = freedesktop::parseKeyFile(file);
      TEST_CHECK(parsed.has_value());
      return std::string(parsed->file.value("Colors:View", "BackgroundNormal").value_or(""));
    };
    TEST_CHECK(qt.catalog().current == "NightSky" && background() == "4,5,6");
    qt.apply("NightSky");
    TEST_CHECK(background() == "12,23,34" && read(file) == "# keep");
    qt.apply("pollen-theme");
    qt.apply("");
    TEST_CHECK(background() == "4,5,6" && qt.catalog().current == "NightSky");
    auto restored = freedesktop::parseKeyFile(file);
    TEST_CHECK(
        restored && restored->file.sectionNames().size() == 2 && restored->file.value("General", "Name") == "Personal"
    );

    qt.apply("NightSky");
    std::ofstream(file) << "[General]\nColorScheme=NightSky\n[Colors:View]\nBackgroundNormal=9,8,7\n"
                           "[UiSettings]\nColorScheme=NightSky\n[Icons]\nTheme=Later\n";
    ConfigService reloaded;
    QtColorScheme restarted(reloaded);
    restarted.apply("NightSky");
    TEST_CHECK(restarted.catalog().changedExternally && background() == "9,8,7" && qtLaunchEnvironment().size() == 2);
    restarted.apply("");
    restored = freedesktop::parseKeyFile(file);
    TEST_CHECK(restored && background() == "9,8,7" && !restored->file.section("UiSettings"));
    TEST_CHECK(restored->file.value("Icons", "Theme") == "Later");
    fs::permissions(file, fs::perms::owner_read);
    restarted.apply("Other");
    TEST_CHECK(restarted.catalog().failed && qtLaunchEnvironment().size() == 2 && background() == "9,8,7");
    fs::permissions(file, fs::perms::owner_all);
    std::ofstream(file) << "[General]\nColorScheme[$i]=Keep\n";
    restarted.apply("Other");
    TEST_CHECK(restarted.catalog().failed && qtLaunchEnvironment().size() == 2);
    std::ofstream(file) << "broken";
    restarted.apply("Other");
    TEST_CHECK(restarted.catalog().failed && read(file) == "broken");
    fs::remove(file);
    restarted.apply("NightSky");
    TEST_CHECK(!restarted.catalog().failed && background() == "12,23,34");
    restarted.apply("");
    TEST_CHECK(!fs::exists(file) && qtLaunchEnvironment().empty());

    // Keep links created after selection and never create a missing link target.
    restarted.apply("NightSky");
    const auto linked = root / "linked-globals";
    fs::rename(file, linked);
    fs::create_symlink(linked.filename(), file);
    restarted.apply("");
    TEST_CHECK(fs::is_symlink(file) && fs::is_empty(linked));
    fs::remove(linked);
    restarted.apply("Other");
    TEST_CHECK(restarted.catalog().failed && fs::is_symlink(file) && !fs::exists(linked));
    fs::remove(file);
  }

  void testCatalogRetry() {
    using pollen::desktop::ipc::community::State;
    ConfigService config;
    HttpClient http;
    http.setOfflineMode(true);
    CommunityTemplateService service(http, config, [] {});
    TEST_CHECK(service.catalog(false).state == State::Loading);
    for (auto& callback : DeferredCall::takePending()) {
      callback();
    }
    TEST_CHECK(service.catalog(false).state == State::Failed);
    TEST_CHECK(service.catalog(true).state == State::Loading);
    TEST_CHECK(service.catalog(true).state == State::Loading);
    auto callbacks = DeferredCall::takePending();
    TEST_CHECK(callbacks.size() == 1);
    callbacks.front()();
    TEST_CHECK(service.catalog(false).state == State::Failed);
  }

  void testTemplateReload(const fs::path& root, const fs::path& generator) {
    for (const auto* invalid :
         {R"(signal = "SIGUSR1")", R"(process = "kitty", signal = "SIGTERM")",
          R"(process = "kitty", signal = "SIGUSR2", command = ["kitty"])", R"(command = [])", R"(command = ["app", 1])",
          R"(command = ["app"], process = "")", R"(command = ["../script"])",
          R"(command = ["app", "reload\u0000extra"])", R"(command = ["app"], extra = true)"}) {
      const auto config = toml::parse(std::string("reload = {") + invalid + "}");
      TEST_CHECK(!parseTemplateReload(*config.get("reload")));
    }
    const auto manifest = root / "reload.toml";
    const auto marker = root / "literal $HOME";
    const auto command = "command = ['touch', '" + marker.string() + "']";
    const auto render = [&](const char* text, const std::string& reload, bool broken = false) {
      std::ofstream(root / "reload.in") << text;
      std::ofstream(manifest)
          << "[templates.example]\ninput_path = 'reload.in'\noutput_path = ['reload.out'"
          << (broken ? ", 'reload.in/invalid'" : "")
          << "]\nreload = { "
          << reload
          << " }\n";
      return process::runSync(
          std::vector<std::string>{generator.string(), "--builtin", "Pollen", "--config", manifest.string()}
      );
    };
    TEST_CHECK(render("first", command));
    TEST_CHECK(fs::remove(marker));
    TEST_CHECK(render("first", command));
    TEST_CHECK(!fs::exists(marker));
    TEST_CHECK(!render("second", command, true));
    TEST_CHECK(!fs::exists(marker));
    TEST_CHECK(render("third", "command = ['false']"));
    TEST_CHECK(read(root / "reload.out") == "third");
    char original[16]{};
    const auto name = "prld" + std::to_string(::getpid());
    TEST_CHECK(::prctl(PR_GET_NAME, original) == 0);
    TEST_CHECK(::prctl(PR_SET_NAME, name.c_str()) == 0);
    TEST_CHECK(render("fourth", command + ", process = '" + name + "x'"));
    TEST_CHECK(!fs::exists(marker));
    TEST_CHECK(render("fifth", command + ", process = '" + name + "'"));
    TEST_CHECK(fs::remove(marker));
    static volatile std::sig_atomic_t received = 0;
    const auto previous = std::signal(SIGUSR1, [](int sig) { received = sig; });
    TEST_CHECK(previous != SIG_ERR);
    TEST_CHECK(render("sixth", "process = '" + name + "', signal = 'SIGUSR1'"));
    TEST_CHECK(received == SIGUSR1);
    TEST_CHECK(std::signal(SIGUSR1, previous) != SIG_ERR);
    TEST_CHECK(::prctl(PR_SET_NAME, original) == 0);
  }
  void testAppearanceRefresh(const fs::path& dir) {
    std::ofstream(dir / "font.in") << "{{ font.family }}|{{ font.monospace }}|{{ font.size }}|{{ font.size_pt }}|{{ "
                                      "cursor.theme }}|{{ cursor.size }}";
    std::ofstream(dir / "icon.in") << "{{ icon_theme }}";
    std::ofstream(dir / "color.in") << "{{ colors.primary.default.hex }}";
    std::ofstream(dir / "config.toml")
        << R"(
      [shell]
      offline_mode = true
      icon_theme = "First"
      [shell.font]
      family = "Test Sans"
      monospace = "Test Mono"
      [theme.templates]
      enable_builtin_templates = false
      builtin_ids = ["qt"]
      [theme.templates.user.config]
      input_path = "color.in"
      post_hook = "printf '{{ config.shell.font.size }} ' >> $HOME/size-hooks"
      hook_async = false
      [theme.templates.user.font]
      index = 10
      input_path = "font.in"
      output_path = "font.out"
      reload = { command = ["touch", ")"
        << (dir / "font-reloaded").string()
        << R"("] }
      pre_hook = "printf P >> $HOME/font-hooks"
      post_hook = "printf F >> $HOME/font-hooks"
      [theme.templates.user.icon]
      input_path = "icon.in"
      output_path_dynamic = "printf D >> $HOME/icon-hooks && echo icon.out"
      post_hook = "printf I >> $HOME/icon-hooks"
      [theme.templates.user.color]
      input_path = "color.in"
      output_path = "color.out"
      pre_hook = "printf C >> $HOME/color-hooks"
      [theme.templates.user.broken]
      input_path = "missing.in"
      output_path = "missing.out"
      [theme.templates.user.disabled]
      enabled = false
      input_path = "font.in"
      output_path = "disabled.out"
    )";
    ConfigService config;
    HttpClient http;
    TemplateApplyService service(config, http);
    const auto palette = expandBuiltinPalette(*findBuiltinPalette("Pollen"));
    const auto home = dir.parent_path();
    auto waitFor = [&](const char* marker, const char* text) {
      auto until = std::chrono::steady_clock::now() + 5s;
      while (read(home / marker) != text) {
        TEST_CHECK(std::chrono::steady_clock::now() < until);
        std::this_thread::sleep_for(10ms);
      }
    };
    service.apply(palette, "dark");
    waitFor("icon-hooks", "DI");
    waitFor("font-hooks", "PF");
    TEST_CHECK(fs::remove(dir / "font-reloaded"));
    waitFor("size-hooks", "10 ");
    TEST_CHECK(read(dir / "font.out") == "Test Sans|Test Mono|13|10|TestCursor|24");
    TEST_CHECK(read(dir / "icon.out") == "First");
    TEST_CHECK(read(dir / "color.out").starts_with('#'));
    // Compositor colors do not depend on the template settings.
    TEST_CHECK(read(home / "umbriel/pollen-theme.toml") == "[colors]");
    const auto colorTime = fs::last_write_time(dir / "color.out");

    const auto set = [&](const nlohmann::json& changes) {
      TEST_CHECK(config.applyOverridesJson(changes, nullptr, false));
      service.apply(palette, "dark");
    };
    service.setHeld(true);
    set({{"shell.font.size", 11.5}});
    set({{"shell.font.size", 12}});
    set({{"shell.icon_theme", "Second"}});
    service.setHeld(false);
    waitFor("font-hooks", "PFPF");
    TEST_CHECK(fs::remove(dir / "font-reloaded"));
    waitFor("icon-hooks", "DIDI");
    waitFor("size-hooks", "10 12 ");
    TEST_CHECK(read(dir / "font.out") == "Test Sans|Test Mono|16|12|TestCursor|24");
    TEST_CHECK(read(dir / "icon.out") == "Second");

    set({{"shell.font.monospace", "Other Mono"}});
    waitFor("font-hooks", "PFPFPF");
    TEST_CHECK(fs::remove(dir / "font-reloaded"));
    TEST_CHECK(read(dir / "font.out") == "Test Sans|Other Mono|16|12|TestCursor|24");
    TEST_CHECK(read(home / "size-hooks") == "10 12 ");
    TEST_CHECK(read(home / "icon-hooks") == "DIDI");
    TEST_CHECK(read(home / "color-hooks") == "C");
    TEST_CHECK(!fs::exists(dir / "disabled.out"));

    // Manual apply still forces hooks, including those on unchanged outputs.
    service.apply(palette, "dark", true);
    waitFor("icon-hooks", "DIDIDI");
    waitFor("font-hooks", "PFPFPFPF");
    TEST_CHECK(!fs::exists(dir / "font-reloaded"));
    waitFor("size-hooks", "10 12 12 ");
    TEST_CHECK(read(home / "color-hooks") == "CC");
    TEST_CHECK(fs::last_write_time(dir / "color.out") == colorTime);
  }
} // namespace

int main(int argc, char** argv) {
  TEST_CHECK(argc == 2);
  char temp[] = "/tmp/pollen-refresh-XXXXXX";
  TEST_CHECK(mkdtemp(temp));
  const fs::path root(temp);
  for (const auto* key :
       {"HOME", "XDG_CONFIG_HOME", "XDG_CONFIG_DIRS", "XDG_DATA_HOME", "XDG_CACHE_HOME", "XDG_STATE_HOME",
        "XDG_RUNTIME_DIR"}) {
    setenv(key, temp, 1);
  }
  unsetenv("UMBRIEL_SOCKET");
  unsetenv("QT_PLUGIN_PATH");
  setenv("DBUS_SESSION_BUS_ADDRESS", ("unix:path=" + (root / "no-bus").string()).c_str(), 1);
  unsetenv("QT_QPA_PLATFORMTHEME");
  unsetenv(kQtStyleOverride);
  unsetenv("KDE_SESSION_VERSION");
  setenv("XDG_DATA_DIRS", ((root / "system").string() + ":" + (root / "prefix/share/").string()).c_str(), 1);
  setenv("XDG_CONFIG_DIRS", (root / "system").c_str(), 1);
  unsetenv("WAYLAND_DISPLAY");
  setenv("XCURSOR_THEME", "TestCursor", 1);
  setenv("GSETTINGS_BACKEND", "memory", 1);
  auto path = fs::absolute(argv[1]).parent_path().string() + ":" + std::getenv("PATH");
  setenv("PATH", path.c_str(), 1);
  setApplicationIdentity(shellApplicationIdentity());
  fs::create_directories(root / "pollen");
  if (std::string_view(argv[1]) == "--private-bus") {
    g_autoptr(GTestDBus) broker = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(broker);
    testLiveQtColors(root);
    g_test_dbus_down(broker);
    fs::remove_all(root);
    return 0;
  }
  testCatalogRetry();
  testTemplateReload(root, fs::absolute(argv[1]));
  testQtWidgetStyles(root);
  testQtColorSchemes(root, fs::absolute(argv[1]));
  testAppearanceRefresh(root / "pollen");
  fs::remove_all(root);
}
