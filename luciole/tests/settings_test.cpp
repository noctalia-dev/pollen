#include "config/settings.h"
#include "fs/gio_ptr.h"
#include "tests/test_check.h"

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <print>
#include <stdexcept>
#include <string_view>
#include <sys/stat.h>
#include <toml++/toml.hpp>
#include <type_traits>
#include <unistd.h>
#include <utility>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace {
  struct Fixture {
    std::filesystem::path directory;
    Fixture() {
      const luciole::GString name(g_dir_make_tmp("luciole-settings-test-XXXXXX", nullptr));
      TEST_CHECK(name != nullptr);
      directory = name.get();
    }
    ~Fixture() {
      std::error_code ignored;
      std::filesystem::remove_all(directory, ignored);
    }
    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    void write(const std::string& name, const std::string& text) const {
      std::ofstream file(directory / name, std::ios::binary);
      file << text;
      TEST_CHECK(file.good());
    }
    luciole::ConfigPaths paths() const {
      return {.base = directory / "config.toml", .overrides = directory / "settings.toml"};
    }
  };

  std::string read(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
  }

  void testBackgroundOpacity() {
    Fixture fixture;
    luciole::ConfigService service(fixture.paths());
    TEST_CHECK(service.reload() && service.settings().browser.backgroundOpacity == 1.0);
    fixture.write("config.toml", "[browser]\nbackground_opacity = 0\n");
    TEST_CHECK(service.reload() && service.settings().browser.backgroundOpacity == 0.0);
    fixture.write("config.toml", "[browser]\nbackground_opacity = 0.4\n");
    TEST_CHECK(service.reload() && service.settings().browser.backgroundOpacity == 0.4);
    const std::array edit{luciole::OverrideEdit{luciole::BrowserPreference::BackgroundOpacity, 0.6}};
    TEST_CHECK(service.saveOverrides(edit) == luciole::AtomicWriteState::Durable);
    TEST_CHECK(service.reload() && service.settings().browser.backgroundOpacity == 0.6);
    TEST_CHECK(read(fixture.paths().overrides).contains("background_opacity = 0.6\n"));
    const std::array reset{luciole::OverrideEdit{luciole::BrowserPreference::BackgroundOpacity, std::nullopt}};
    TEST_CHECK(service.saveOverrides(reset) == luciole::AtomicWriteState::Durable);
    TEST_CHECK(service.reload() && service.settings().browser.backgroundOpacity == 0.4);
    for (const auto* value : {"-0.1", "1.5", "nan", "true", "'0.5'"}) {
      fixture.write("config.toml", std::format("[browser]\nbackground_opacity = {}\n", value));
      TEST_CHECK(!service.reload() && service.settings().browser.backgroundOpacity == 0.4);
      TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
    }
  }

  void testTerminalCommand() {
    Fixture fixture;
    luciole::ConfigService service(fixture.paths());
    TEST_CHECK(service.reload() && service.settings().browser.terminalCommand.empty());
    fixture.write("config.toml", "[browser]\nterminal_command = 'foot --app-id=Luciole'\n");
    TEST_CHECK(service.reload() && service.settings().browser.terminalCommand == "foot --app-id=Luciole");
    const std::array edit{luciole::OverrideEdit{luciole::BrowserPreference::TerminalCommand, std::string("kitty")}};
    TEST_CHECK(service.saveOverrides(edit) == luciole::AtomicWriteState::Durable);
    TEST_CHECK(service.reload() && service.settings().browser.terminalCommand == "kitty");
    const std::array reset{luciole::OverrideEdit{luciole::BrowserPreference::TerminalCommand, std::nullopt}};
    TEST_CHECK(service.saveOverrides(reset) == luciole::AtomicWriteState::Durable);
    TEST_CHECK(service.reload() && service.settings().browser.terminalCommand == "foot --app-id=Luciole");
    fixture.write("config.toml", "[browser]\nterminal_command = 42\n");
    TEST_CHECK(!service.reload() && service.settings().browser.terminalCommand == "foot --app-id=Luciole");
    fixture.write("config.toml", "[browser]\nterminal_command = \"foot\\nkitty\"\n");
    TEST_CHECK(!service.reload());
  }

  // Loads one setting and checks that it changes its own field and nothing else.
  template <class T>
  void checkLoaded(
      std::string_view key, std::string_view text, luciole::PreferenceKey<T> preference,
      std::type_identity_t<T>& (*field)(luciole::BrowserSettings&), std::type_identity_t<T> value
  ) {
    Fixture fixture;
    fixture.write("config.toml", std::format("[browser]\n{} = {}\n", key, text));
    const auto loaded = luciole::loadSettings(fixture.paths());
    luciole::BrowserSettings expected;
    field(expected) = value;
    TEST_CHECK(loaded && loaded->browser == expected);
    TEST_CHECK(luciole::preferenceValue(loaded->browser, preference) == value);
  }

  void testBooleanPreferences() {
    using P = luciole::BrowserPreference;
    using S = luciole::BrowserSettings;
    // These defaults guard against data loss.
    TEST_CHECK(S{}.confirmPermanentDeletion);
    TEST_CHECK(S{}.confirmDriveRemoval);
    struct Case {
      std::string_view key;
      luciole::PreferenceKey<bool> preference;
      bool& (*field)(S&);
    };
    const std::array cases{
        Case{"always_show_full_path", P::AlwaysShowFullPath, [](S& s) -> bool& { return s.alwaysShowFullPath; }},
        Case{
            "single_click_location_edit", P::SingleClickLocationEdit,
            [](S& s) -> bool& { return s.singleClickLocationEdit; }
        },
        Case{
            "confirm_permanent_deletion", P::ConfirmPermanentDeletion,
            [](S& s) -> bool& { return s.confirmPermanentDeletion; }
        },
        Case{"confirm_drive_removal", P::ConfirmDriveRemoval, [](S& s) -> bool& { return s.confirmDriveRemoval; }},
        Case{
            "show_permanent_deletion", P::ShowPermanentDeletion, [](S& s) -> bool& { return s.showPermanentDeletion; }
        },
        Case{"switch_to_new_tab", P::SwitchToNewTab, [](S& s) -> bool& { return s.switchToNewTab; }},
        Case{"tabs_per_pane", P::TabsPerPane, [](S& s) -> bool& { return s.tabsPerPane; }},
        Case{"restore_last_window", P::RestoreLastWindow, [](S& s) -> bool& { return s.restoreLastWindow; }},
        Case{"single_window", P::SingleWindow, [](S& s) -> bool& { return s.singleWindow; }},
        Case{"always_show_tab_bar", P::AlwaysShowTabBar, [](S& s) -> bool& { return s.alwaysShowTabBar; }},
        Case{"center_tabs", P::CenterTabs, [](S& s) -> bool& { return s.centerTabs; }},
        Case{"always_show_status_bar", P::AlwaysShowStatusBar, [](S& s) -> bool& { return s.alwaysShowStatusBar; }},
        Case{"context_menu_icons", P::ContextMenuIcons, [](S& s) -> bool& { return s.contextMenuIcons; }},
        Case{"show_close_buttons", P::ShowCloseButtons, [](S& s) -> bool& { return s.showCloseButtons; }},
        Case{"show_sidebar_button", P::ShowSidebarButton, [](S& s) -> bool& { return s.showSidebarButton; }},
        Case{"show_parent_button", P::ShowParentButton, [](S& s) -> bool& { return s.showParentButton; }},
        Case{"show_search_field", P::ShowSearchField, [](S& s) -> bool& { return s.showSearchField; }},
        Case{"show_new_folder_button", P::ShowNewFolderButton, [](S& s) -> bool& { return s.showNewFolderButton; }},
        Case{"show_sort_button", P::ShowSortButton, [](S& s) -> bool& { return s.showSortButton; }},
        Case{"show_view_switch", P::ShowViewSwitch, [](S& s) -> bool& { return s.showViewSwitch; }},
        Case{"show_folder_in_title", P::ShowFolderInTitle, [](S& s) -> bool& { return s.showFolderInTitle; }},
        Case{"hidden_last", P::HiddenLast, [](S& s) -> bool& { return s.sort.hiddenLast; }},
        Case{"show_file_tooltips", P::ShowFileTooltips, [](S& s) -> bool& { return s.showFileTooltips; }},
        Case{"show_sidebar", P::ShowSidebar, [](S& s) -> bool& { return s.showSidebar; }},
        Case{"show_network", P::ShowNetwork, [](S& s) -> bool& { return s.showNetwork; }},
        Case{"miller_show_parents", P::MillerShowParents, [](S& s) -> bool& { return s.millerShowParents; }},
    };
    for (const auto& [key, preference, field] : cases) {
      S defaults;
      const bool value = !field(defaults);
      checkLoaded(key, value ? "true" : "false", preference, field, value);
    }
  }

  template <class T>
  void checkSpellings(
      std::string_view key, luciole::PreferenceKey<T> preference,
      std::type_identity_t<T>& (*field)(luciole::BrowserSettings&),
      std::initializer_list<std::pair<std::string_view, std::type_identity_t<T>>> spellings
  ) {
    for (const auto& [name, value] : spellings) {
      checkLoaded(key, std::format("'{}'", name), preference, field, value);
    }
  }

  void testEnumPreferences() {
    using P = luciole::BrowserPreference;
    using S = luciole::BrowserSettings;
    using Truncation = luciole::FilenameTruncation;
    using Date = luciole::DateFormat;
    using Time = luciole::TimeFormat;
    using Drop = luciole::DropAction;
    using Format = luciole::ArchiveFormat;
    using Level = luciole::ArchiveCompressionLevel;
    using Group = luciole::Grouping;
    using Operations = luciole::OperationsButton;
    using View = luciole::ViewMode;
    checkSpellings(
        "filename_truncation", P::FilenameTruncation, [](S& s) -> auto& { return s.presentation.filenameTruncation; },
        {{"middle", Truncation::Middle}, {"end", Truncation::End}}
    );
    checkSpellings(
        "date_format", P::DateFormat, [](S& s) -> auto& { return s.presentation.dateFormat; },
        {{"iso", Date::Iso}, {"friendly", Date::Friendly}, {"relative", Date::Relative}}
    );
    checkSpellings(
        "time_format", P::TimeFormat, [](S& s) -> auto& { return s.presentation.timeFormat; },
        {{"24h", Time::Hour24}, {"12h", Time::Hour12}}
    );
    checkSpellings(
        "drop_action", P::DropAction, [](S& s) -> auto& { return s.dropAction; },
        {{"menu", Drop::Menu}, {"copy", Drop::Copy}, {"move", Drop::Move}}
    );
    checkSpellings(
        "archive_format", P::ArchiveFormat, [](S& s) -> auto& { return s.archiveFormat; },
        {{"zip", Format::Zip},
         {"tar", Format::Tar},
         {"tar_gzip", Format::TarGzip},
         {"tar_bzip2", Format::TarBzip2},
         {"tar_zstd", Format::TarZstd},
         {"tar_xz", Format::TarXz},
         {"seven_zip", Format::SevenZip}}
    );
    checkSpellings(
        "archive_compression_level", P::ArchiveCompressionLevel,
        [](S& s) -> auto& { return s.archiveCompressionLevel; },
        {{"fast", Level::Fast}, {"balanced", Level::Balanced}, {"maximum", Level::Maximum}}
    );
    checkSpellings(
        "group_by", P::GroupBy, [](S& s) -> auto& { return s.sort.grouping; },
        {{"none", Group::None}, {"type", Group::Type}, {"modified", Group::Modified}}
    );
    checkSpellings(
        "operations_button", P::OperationsButton, [](S& s) -> auto& { return s.operationsButton; },
        {{"always", Operations::Always}, {"busy", Operations::Busy}, {"never", Operations::Never}}
    );
    checkSpellings(
        "view_mode", P::ViewMode, [](S& s) -> auto& { return s.viewMode; },
        {{"list", View::List}, {"grid", View::Grid}, {"miller", View::Miller}}
    );
  }

  void testNumberPreferences() {
    using P = luciole::BrowserPreference;
    using S = luciole::BrowserSettings;
    checkLoaded(
        "corner_radius_scale", "1.5", P::CornerRadiusScale, [](S& s) -> auto& { return s.cornerRadiusScale; }, 1.5
    );
    checkLoaded("disk_usage_limit", "10000", P::DiskUsageLimit, [](S& s) -> auto& { return s.diskUsageLimit; }, 10000);
    checkLoaded("preview_width", "444", P::PreviewWidth, [](S& s) -> auto& { return s.previewWidth; }, 444);
    checkLoaded(
        "miller_column_width", "300", P::MillerColumnWidth, [](S& s) -> auto& { return s.millerColumnWidth; }, 300
    );
  }

  void testBackupPreference() {
    Fixture fixture;
    luciole::ConfigService service(fixture.paths());
    TEST_CHECK(service.reload());
    TEST_CHECK(service.settings().browser.showBackups && !service.settings().browser.showHidden);
    fixture.write("config.toml", "[browser]\nshow_backups = false\nshow_hidden = true\n");
    TEST_CHECK(service.reload() && !service.settings().browser.showBackups && service.settings().browser.showHidden);
    const std::array on{luciole::OverrideEdit{luciole::BrowserPreference::ShowBackups, true}};
    TEST_CHECK(service.saveOverrides(on) == luciole::AtomicWriteState::Durable);
    luciole::ConfigService restored(fixture.paths());
    TEST_CHECK(restored.reload());
    TEST_CHECK(restored.settings().browser.showBackups && restored.settings().browser.showHidden);
    const std::array off{luciole::OverrideEdit{luciole::BrowserPreference::ShowBackups, false}};
    TEST_CHECK(restored.saveOverrides(off) == luciole::AtomicWriteState::Durable);
    TEST_CHECK(!restored.settings().browser.showBackups && restored.settings().browser.showHidden);
    const std::array reset{luciole::OverrideEdit{luciole::BrowserPreference::ShowBackups, std::nullopt}};
    TEST_CHECK(restored.saveOverrides(reset) == luciole::AtomicWriteState::Durable);
    TEST_CHECK(!restored.settings().browser.showBackups && restored.settings().browser.showHidden);
    TEST_CHECK(!read(fixture.paths().overrides).contains("show_backups"));
    for (const auto* value : {"'false'", "0", "[]"}) {
      fixture.write("config.toml", std::format("[browser]\nshow_backups = {}\n", value));
      TEST_CHECK(!restored.reload() && !restored.settings().browser.showBackups);
    }
  }

  void testPresentationSettings() {
    using P = luciole::BrowserPreference;
    using State = luciole::AtomicWriteState;
    Fixture fixture;
    luciole::ConfigService settings(fixture.paths());
    TEST_CHECK(settings.reload());
    TEST_CHECK(settings.settings().browser.presentation == luciole::BrowsePresentation{});
    fixture.write(
        "config.toml",
        "[browser]\ndensity = 'comfortable'\nshow_type_caption = true\nshow_emblems = false\nshow_hidden = true\n"
    );
    TEST_CHECK(settings.reload());
    TEST_CHECK(settings.settings().browser.presentation.density == luciole::ViewDensity::Comfortable);
    TEST_CHECK(settings.settings().browser.presentation.captions.type);
    const std::array edits{
        luciole::OverrideEdit{P::Density, luciole::ViewDensity::Compact},
        luciole::OverrideEdit{P::ShowSizeCaption, true}, luciole::OverrideEdit{P::ShowTypeCaption, false},
        luciole::OverrideEdit{P::ShowModifiedCaption, true}, luciole::OverrideEdit{P::ShowEmblems, true}
    };
    TEST_CHECK(settings.saveOverrides(edits) == State::Durable);
    luciole::ConfigService restored(fixture.paths());
    TEST_CHECK(restored.reload());
    const luciole::BrowsePresentation expected{luciole::ViewDensity::Compact, {true, false, true}, true};
    TEST_CHECK(restored.settings().browser.presentation == expected && restored.settings().browser.showHidden);
    const auto before = read(fixture.paths().overrides);
    const std::array invalid{luciole::OverrideEdit{P::Density, static_cast<luciole::ViewDensity>(255)}};
    TEST_CHECK(restored.saveOverrides(invalid) == State::NotCommitted);
    TEST_CHECK(read(fixture.paths().overrides) == before);
    const std::array reset{
        luciole::OverrideEdit{P::Density, std::nullopt}, luciole::OverrideEdit{P::ShowSizeCaption, std::nullopt},
        luciole::OverrideEdit{P::ShowTypeCaption, std::nullopt},
        luciole::OverrideEdit{P::ShowModifiedCaption, std::nullopt}, luciole::OverrideEdit{P::ShowEmblems, std::nullopt}
    };
    TEST_CHECK(restored.saveOverrides(reset) == State::Durable);
    const luciole::BrowsePresentation inherited{luciole::ViewDensity::Comfortable, {false, true, false}, false};
    TEST_CHECK(restored.settings().browser.presentation == inherited && restored.settings().browser.showHidden);
    for (const auto* invalidValue :
         {"density = 'large'", "density = true", "show_size_caption = 'true'", "show_type_caption = 1",
          "show_modified_caption = []", "show_emblems = 'false'"}) {
      fixture.write("config.toml", std::format("[browser]\n{}\n", invalidValue));
      TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
      TEST_CHECK(!restored.reload() && restored.settings().browser.presentation == inherited);
    }
  }

  void testSchemaAndDiagnostics() {
    Fixture fixture;
    fixture.write(
        "config.toml",
        "schema_version = 1\n[browser]\nshow_hidden = true\nsort_by = 'modified'\n"
        "sort_descending = true\ndirectories_first = false\nview_mode = 'grid'\n"
    );
    TEST_CHECK(luciole::validateConfigFile(fixture.paths().base).empty());
    fixture.write("settings.toml", "invalid adjacent override");
    TEST_CHECK(luciole::validateConfigFile(fixture.paths().base).empty());
    fixture.write("config.toml", "unexpected = 1\n[browser]\nshow_hidden = 1\nsort_by = 'date'\nunknown = false\n");
    const auto errors = luciole::validateConfigFile(fixture.paths().base);
    TEST_CHECK(errors.size() == 4);
    bool foundLine = false;
    for (const auto& error : errors) {
      TEST_CHECK(error.file == fixture.paths().base && error.line > 0 && error.column > 0);
      if (error.key == "browser.show_hidden") {
        foundLine = error.line == 3 && error.format().contains("config.toml:3:") && error.message.contains("boolean");
      }
    }
    TEST_CHECK(foundLine);
    for (const auto& invalid :
         {"schema_version = 2", "schema_version = true", "schema_version = 1.0", "browser = false",
          "[browser]\nshow_hidden = 'true'", "[browser]\nsort_by = 1", "[browser]\nview_mode = true",
          "[browser]\nview_mode = 'icons'", "[browser]\nshow_hidden = true\nshow_hidden = false", "broken = [",
          "theme = {}"}) {
      fixture.write("config.toml", invalid);
      TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
    }
    fixture.write("config.toml", "");
    TEST_CHECK(luciole::validateConfigFile(fixture.paths().base).empty());
    fixture.write("config.toml", "[browser]\nsort_by = 'type'\n");
    std::filesystem::remove(fixture.paths().overrides);
    const auto typed = luciole::loadSettings(fixture.paths());
    TEST_CHECK(typed && typed->browser.sort.field == luciole::SortField::Type);
  }

  void testUnknownSettings() {
    Fixture fixture;
    const std::string base = "schema_version = 1\nfuture_root = ['keep', 'these']\n[browser]\n"
                             "sort_by = 'size'\nshow_hidden = true\nfuture_setting = { value = 17 }\n";
    const std::string overrides =
        "schema_version = 1\n[future_section]\nenabled = true\n[browser]\n"
        "show_hidden = false\nshow_tab_bar_with_single_tab = true\nfuture_array = [1, 2, 3]\n";
    fixture.write("config.toml", base);
    fixture.write("settings.toml", overrides);
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(config.reload() && config.issues().empty());
    TEST_CHECK(
        !config.settings().browser.showHidden && config.settings().browser.sort.field == luciole::SortField::Size
    );
    TEST_CHECK(read(fixture.paths().base) == base && read(fixture.paths().overrides) == overrides);
    const auto inherited = luciole::loadInheritedSettings(fixture.paths());
    TEST_CHECK(inherited && inherited->browser.showHidden);
    const auto diagnostics = luciole::validateConfigFile(fixture.paths().overrides);
    TEST_CHECK(diagnostics.size() == 3);
    TEST_CHECK(std::ranges::any_of(diagnostics, [](const auto& issue) {
      return issue.key == "browser.show_tab_bar_with_single_tab" && issue.line > 0 && issue.column > 0;
    }));
    const std::array edit{luciole::OverrideEdit{luciole::BrowserPreference::GridIconSize, 96}};
    TEST_CHECK(config.saveOverrides(edit) == luciole::AtomicWriteState::Durable);
    const auto saved = toml::parse(read(fixture.paths().overrides));
    TEST_CHECK(saved["browser"]["show_tab_bar_with_single_tab"].value<bool>() == true);
    TEST_CHECK(saved["future_section"]["enabled"].value<bool>() == true);
    TEST_CHECK(saved["browser"]["future_array"].as_array()->size() == 3);
    TEST_CHECK(saved["browser"]["future_array"][2].value<int>() == 3);
    const auto bytes = read(fixture.paths().overrides);
    TEST_CHECK(config.saveOverrides(edit) == luciole::AtomicWriteState::Unchanged);
    TEST_CHECK(read(fixture.paths().overrides) == bytes && read(fixture.paths().base) == base);
    TEST_CHECK(config.saveOverrides(luciole::inheritAllPreferences()) == luciole::AtomicWriteState::Durable);
    const auto reset = toml::parse(read(fixture.paths().overrides));
    TEST_CHECK(!reset["browser"]["grid_icon_size"] && !reset["browser"]["show_hidden"]);
    TEST_CHECK(reset["browser"]["show_tab_bar_with_single_tab"].value<bool>() == true);
    TEST_CHECK(reset["future_section"]["enabled"].value<bool>() == true);
    TEST_CHECK(config.reload() && config.settings().browser.showHidden);
    const auto lastGood = config.settings();
    fixture.write("settings.toml", "[browser]\nshow_tab_bar_with_single_tab = true\nshow_hidden = 42\n");
    TEST_CHECK(!config.reload() && config.settings() == lastGood);
    TEST_CHECK(config.issues().size() == 1 && config.issues().front().key == "browser.show_hidden");
    fixture.write("settings.toml", "[browser]\nshow_tab_bar_with_single_tab = true\nshow_hidden = false\n");
    TEST_CHECK(config.reload() && !config.settings().browser.showHidden && config.issues().empty());
  }

  void testLayersAndReload() {
    Fixture fixture;
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(config.reload() && config.settings() == luciole::Settings{});
    fixture.write(
        "config.toml", "[browser]\nshow_hidden = true\nsort_by = 'size'\nsort_descending = true\nview_mode = 'grid'\n"
    );
    TEST_CHECK(config.reload() && config.settings().browser.viewMode == luciole::ViewMode::Grid);
    fixture.write("settings.toml", "[browser]\nshow_hidden = false\ndirectories_first = false\nview_mode = 'list'\n");
    TEST_CHECK(config.reload());
    const auto& browser = config.settings().browser;
    TEST_CHECK(
        !browser.showHidden
        && browser.sort.field == luciole::SortField::Size
        && browser.sort.descending
        && !browser.sort.directoriesFirst
        && browser.viewMode == luciole::ViewMode::List
    );
    const auto lastGood = config.settings();
    fixture.write("settings.toml", "[browser]\nview_mode = 'unknown'\n");
    TEST_CHECK(!config.reload() && config.settings() == lastGood && !config.issues().empty());
    fixture.write("config.toml", "[browser]\nshow_hidden = 'not-a-boolean'\n");
    fixture.write("settings.toml", "[browser]\nshow_hidden = true\n");
    TEST_CHECK(!config.reload() && config.settings() == lastGood);
    std::filesystem::remove(fixture.paths().base);
    std::filesystem::remove(fixture.paths().overrides);
    TEST_CHECK(config.reload() && config.issues().empty() && config.settings() == luciole::Settings{});
  }

  void testFilesAndLimits() {
    Fixture fixture;
    TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
    fixture.write("target.toml", "[browser]\nshow_hidden = true\n");
    const auto target = fixture.directory / "target.toml";
    std::filesystem::create_symlink(target, fixture.paths().base);
    TEST_CHECK(::chmod(target.c_str(), 0444) == 0);
    luciole::ConfigService config(fixture.paths());
    const auto original = read(target);
    TEST_CHECK(config.reload() && config.settings().browser.showHidden);
    TEST_CHECK(read(target) == original && std::filesystem::is_symlink(fixture.paths().base));
    std::filesystem::remove(fixture.paths().base);
    std::filesystem::create_symlink(fixture.directory / "missing-target", fixture.paths().base);
    TEST_CHECK(!config.reload());
    std::filesystem::remove(fixture.paths().base);
    std::filesystem::create_directory(fixture.paths().base);
    TEST_CHECK(!config.reload());
    std::filesystem::remove(fixture.paths().base);
    TEST_CHECK(::mkfifo(fixture.paths().base.c_str(), 0600) == 0);
    TEST_CHECK(!config.reload());
    std::filesystem::remove(fixture.paths().base);
    std::string bounded(256 * 1024, '#');
    fixture.write("config.toml", bounded);
    TEST_CHECK(config.reload());
    bounded.push_back('#');
    fixture.write("config.toml", bounded);
    TEST_CHECK(!config.reload() && config.issues().front().message.contains("256 KiB"));
    if (::geteuid() != 0) {
      fixture.write("config.toml", "");
      TEST_CHECK(::chmod(fixture.paths().base.c_str(), 0000) == 0);
      const bool loaded = config.reload();
      ::chmod(fixture.paths().base.c_str(), 0600);
      TEST_CHECK(!loaded);
    }
  }

  void testGridIconSize() {
    Fixture fixture;
    using Preference = luciole::BrowserPreference;
    using State = luciole::AtomicWriteState;
    for (const auto* value : {"0", "31", "49", "129", "257", "-32", "64.0", "true", "'64'", "9223372036854775807"}) {
      fixture.write("config.toml", std::string("[browser]\ngrid_icon_size = ") + value + "\n");
      TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
    }
    fixture.write("config.toml", "[browser]\ngrid_icon_size = 64\n");
    fixture.write("settings.toml", "[browser]\ngrid_icon_size = 96\nshow_hidden = true\n");
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(config.reload() && config.settings().browser.gridIconSize == 96);
    for (const int size : {32, 256}) {
      const std::array zoom{luciole::OverrideEdit{Preference::GridIconSize, size}};
      TEST_CHECK(config.saveOverrides(zoom) == State::Durable);
      const auto loaded = luciole::loadSettings(fixture.paths());
      TEST_CHECK(loaded && loaded->browser.gridIconSize == size && loaded->browser.showHidden);
    }
    const auto previous = read(fixture.paths().overrides);
    const std::array invalid{luciole::OverrideEdit{Preference::GridIconSize, 33}};
    TEST_CHECK(config.saveOverrides(invalid) == State::NotCommitted && read(fixture.paths().overrides) == previous);
    const std::array reset{luciole::OverrideEdit{Preference::GridIconSize, std::nullopt}};
    TEST_CHECK(
        config.saveOverrides(reset) == State::Durable
        && config.settings().browser.gridIconSize == 64
        && !read(fixture.paths().overrides).contains("grid_icon_size")
    );
  }

  void testRowIconSizes() {
    using Preference = luciole::BrowserPreference;
    struct Case {
      std::string key;
      luciole::PreferenceKey<int> preference;
      int luciole::BrowserSettings::* field;
    };
    for (const auto& [key, preference, field] : {
             Case{"list_icon_size", Preference::ListIconSize, &luciole::BrowserSettings::listIconSize},
             Case{"miller_icon_size", Preference::MillerIconSize, &luciole::BrowserSettings::millerIconSize},
         }) {
      Fixture fixture;
      fixture.write("config.toml", "[browser]\n" + key + " = 48\n");
      luciole::ConfigService config(fixture.paths());
      TEST_CHECK(config.reload() && (config.settings().browser.*field) == 48);
      // 0 restores the view's default size, even over a base file that sets one.
      const std::array automatic{luciole::OverrideEdit{preference, 0}};
      TEST_CHECK(config.saveOverrides(automatic) == luciole::AtomicWriteState::Durable);
      const auto saved = luciole::loadSettings(fixture.paths());
      TEST_CHECK(saved && (saved->browser.*field) == 0);
      fixture.write("config.toml", "[browser]\n" + key + " = 21\n");
      TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
    }
  }

  void testFolderSizeLimit() {
    Fixture fixture;
    fixture.write("config.toml", "");
    const auto defaults = luciole::loadSettings(fixture.paths());
    TEST_CHECK(defaults && defaults->browser.folderSizeLimit == 1000000);
    for (const int limit : luciole::kFolderSizeLimits) {
      fixture.write("config.toml", "[browser]\nfolder_size_limit = " + std::to_string(limit) + "\n");
      const auto loaded = luciole::loadSettings(fixture.paths());
      TEST_CHECK(loaded && loaded->browser.folderSizeLimit == limit);
    }
    for (const auto* value : {"-1", "1", "500000", "1000000.0", "true", "'0'"}) {
      fixture.write("config.toml", std::string("[browser]\nfolder_size_limit = ") + value + "\n");
      TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
    }
    fixture.write("config.toml", "");
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(config.reload());
    const std::array unlimited{luciole::OverrideEdit{luciole::BrowserPreference::FolderSizeLimit, 0}};
    TEST_CHECK(config.saveOverrides(unlimited) == luciole::AtomicWriteState::Durable);
    const auto saved = luciole::loadSettings(fixture.paths());
    TEST_CHECK(saved && saved->browser.folderSizeLimit == 0);
    TEST_CHECK(luciole::folderSizeItemLimit(0) == std::numeric_limits<std::size_t>::max());
    TEST_CHECK(luciole::folderSizeItemLimit(10000) == 10000);
    TEST_CHECK(luciole::diskUsageItemLimit(0) == std::numeric_limits<std::size_t>::max());
  }

  void testSidebarWidth() {
    using Preference = luciole::BrowserPreference;
    using State = luciole::AtomicWriteState;
    Fixture fixture;
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(config.reload() && config.settings().browser.sidebarWidth == 206);
    fixture.write("config.toml", "[browser]\nsidebar_width = 280\nshow_hidden = true\n");
    fixture.write("settings.toml", "[browser]\nsidebar_width = 160\nview_mode = 'grid'\n");
    TEST_CHECK(config.reload() && config.settings().browser.sidebarWidth == 160);
    for (const auto* invalid : {"159", "401", "true", "200.0", "'200'"}) {
      fixture.write("settings.toml", std::string("[browser]\nsidebar_width = ") + invalid + "\n");
      TEST_CHECK(!config.reload() && config.settings().browser.sidebarWidth == 160);
      TEST_CHECK(config.issues().front().key == "browser.sidebar_width");
    }
    fixture.write("settings.toml", "[browser]\nview_mode = 'grid'\n");
    const std::array width{luciole::OverrideEdit{Preference::SidebarWidth, 400}};
    TEST_CHECK(config.saveOverrides(width) == State::Durable);
    luciole::ConfigService reloaded(fixture.paths());
    TEST_CHECK(
        reloaded.reload()
        && reloaded.settings().browser.sidebarWidth == 400
        && reloaded.settings().browser.viewMode == luciole::ViewMode::Grid
        && reloaded.settings().browser.showHidden
    );
    const auto before = read(fixture.paths().overrides);
    for (const auto& value :
         {luciole::OverrideEdit{Preference::SidebarWidth, 159}, luciole::OverrideEdit{Preference::SidebarWidth, 401}}) {
      const std::array invalid{value};
      TEST_CHECK(config.saveOverrides(invalid) == State::NotCommitted && read(fixture.paths().overrides) == before);
    }
    const std::array inherit{luciole::OverrideEdit{Preference::SidebarWidth, std::nullopt}};
    TEST_CHECK(
        config.saveOverrides(inherit) == State::Durable
        && config.settings().browser.sidebarWidth == 280
        && !read(fixture.paths().overrides).contains("sidebar_width")
    );
    TEST_CHECK(read(fixture.paths().base) == "[browser]\nsidebar_width = 280\nshow_hidden = true\n");
  }

  void testPreviewVisibility() {
    using P = luciole::BrowserPreference;
    Fixture fixture;
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(config.reload() && config.settings().browser.showPreview);
    fixture.write("config.toml", "[browser]\nshow_preview = true\nshow_hidden = true\n");
    TEST_CHECK(config.reload() && config.settings().browser.showPreview);
    TEST_CHECK(
        config.saveOverrides(std::array{luciole::OverrideEdit{P::ShowPreview, false}})
        == luciole::AtomicWriteState::Durable
    );
    const auto loaded = luciole::loadSettings(fixture.paths());
    TEST_CHECK(loaded && !loaded->browser.showPreview && loaded->browser.showHidden);
    TEST_CHECK(
        config.saveOverrides(std::array{luciole::OverrideEdit{P::ShowPreview, std::nullopt}})
            == luciole::AtomicWriteState::Durable
        && config.settings().browser.showPreview
    );
    // File picker windows keep their own preview visibility, hidden by default.
    TEST_CHECK(!config.settings().browser.chooserShowPreview);
    TEST_CHECK(
        config.saveOverrides(std::array{luciole::OverrideEdit{P::ChooserShowPreview, true}})
        == luciole::AtomicWriteState::Durable
    );
    TEST_CHECK(config.settings().browser.chooserShowPreview && config.settings().browser.showPreview);
    // The picker's layout is separate too.
    TEST_CHECK(
        config.saveOverrides(std::array{luciole::OverrideEdit{P::ChooserViewMode, luciole::ViewMode::Grid}})
        == luciole::AtomicWriteState::Durable
    );
    TEST_CHECK(
        config.settings().browser.chooserViewMode == luciole::ViewMode::Grid
        && config.settings().browser.viewMode == luciole::ViewMode::List
    );
    fixture.write("config.toml", "[browser]\nchooser_view_mode = 'miller'\n");
    TEST_CHECK(luciole::validateConfigFile(fixture.paths().base).empty());
    fixture.write("config.toml", "[browser]\nchooser_view_mode = 'tree'\n");
    TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
    fixture.write("config.toml", "[browser]\nshow_preview = 'true'\n");
    TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
  }

  void testToolbarOrder() {
    using Preference = luciole::BrowserPreference;
    using State = luciole::AtomicWriteState;
    using luciole::ToolbarItem;
    Fixture fixture;
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(config.reload() && config.settings().browser.toolbarOrder == luciole::kDefaultToolbarOrder);
    // Listed items come first; the rest follow in their default order.
    fixture.write("config.toml", "[browser]\ntoolbar_order = [\"menu\", \"search\", \"back\"]\n");
    TEST_CHECK(config.reload());
    const auto& order = config.settings().browser.toolbarOrder;
    TEST_CHECK(
        order[0] == ToolbarItem::Menu
        && order[1] == ToolbarItem::Search
        && order[2] == ToolbarItem::Back
        && order[3] == ToolbarItem::Sidebar
        && order[4] == ToolbarItem::Forward
        && order[11] == ToolbarItem::Operations
        && luciole::validToolbarOrder(order)
    );
    auto swapped = luciole::kDefaultToolbarOrder;
    std::swap(swapped[0], swapped[11]);
    TEST_CHECK(
        config.saveOverrides(std::array{luciole::OverrideEdit{Preference::ToolbarOrder, swapped}}) == State::Durable
    );
    const auto loaded = luciole::loadSettings(fixture.paths());
    TEST_CHECK(
        loaded && loaded->browser.toolbarOrder == swapped && read(fixture.paths().overrides).contains("toolbar_order")
    );
    for (const auto* value : {"[]", R"(["back", "back"])", "[\"toolbar\"]", "\"back\"", "[1]"}) {
      fixture.write("config.toml", std::string("[browser]\ntoolbar_order = ") + value + "\n");
      TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
    }
  }

  void testMoveToolbarItem() {
    using luciole::ToolbarItem;
    const auto all = [](ToolbarItem) { return true; };
    const auto defaults = luciole::kDefaultToolbarOrder;
    const auto right = luciole::moveToolbarItem(defaults, ToolbarItem::Back, 1, all);
    TEST_CHECK(right && (*right)[1] == ToolbarItem::Forward && (*right)[2] == ToolbarItem::Back);
    TEST_CHECK(!luciole::moveToolbarItem(defaults, ToolbarItem::Sidebar, -1, all));
    TEST_CHECK(!luciole::moveToolbarItem(defaults, ToolbarItem::Menu, 1, all));
    TEST_CHECK(!luciole::moveToolbarItem(defaults, ToolbarItem::Back, 2, all));
    // Hidden items are skipped and keep their slots.
    const auto noForward = [](ToolbarItem item) { return item != ToolbarItem::Forward; };
    const auto skipped = luciole::moveToolbarItem(defaults, ToolbarItem::Back, 1, noForward);
    TEST_CHECK(
        skipped
        && (*skipped)[1] == ToolbarItem::Parent
        && (*skipped)[2] == ToolbarItem::Forward
        && (*skipped)[3] == ToolbarItem::Back
    );
  }

  void testDetailsColumnVisibility() {
    using Preference = luciole::BrowserPreference;
    using State = luciole::AtomicWriteState;
    struct Column {
      const char* key;
      luciole::PreferenceKey<bool> preference;
      bool luciole::DetailsColumnVisibility::* member;
    };
    const std::array columns{
        Column{"show_type_column", Preference::ShowTypeColumn, &luciole::DetailsColumnVisibility::type},
        Column{"show_size_column", Preference::ShowSizeColumn, &luciole::DetailsColumnVisibility::size},
        Column{"show_modified_column", Preference::ShowModifiedColumn, &luciole::DetailsColumnVisibility::modified},
    };
    for (const auto& column : columns) {
      Fixture fixture;
      luciole::ConfigService config(fixture.paths());
      TEST_CHECK(config.reload() && config.settings().browser.columns == luciole::DetailsColumnVisibility{});
      const auto base = std::string("[browser]\n") + column.key + " = false\nshow_hidden = true\n";
      fixture.write("config.toml", base);
      fixture.write("settings.toml", std::string("[browser]\n") + column.key + " = true\ngrid_icon_size = 64\n");
      TEST_CHECK(config.reload() && config.settings().browser.columns.*column.member);
      const std::array hide{luciole::OverrideEdit{column.preference, false}};
      TEST_CHECK(config.saveOverrides(hide) == State::Durable);
      const auto loaded = luciole::loadSettings(fixture.paths());
      TEST_CHECK(
          loaded
          && !(loaded->browser.columns.*column.member)
          && loaded->browser.showHidden
          && loaded->browser.gridIconSize == 64
      );
      const std::array inherit{luciole::OverrideEdit{column.preference, std::nullopt}};
      TEST_CHECK(
          config.saveOverrides(inherit) == State::Durable
          && !(config.settings().browser.columns.*column.member)
          && !read(fixture.paths().overrides).contains(column.key)
      );
      const std::array show{luciole::OverrideEdit{column.preference, true}};
      TEST_CHECK(config.saveOverrides(show) == State::Durable && config.settings().browser.columns.*column.member);
      TEST_CHECK(read(fixture.paths().base) == base);
      for (const auto* value : {"0", "'false'", "[]"}) {
        fixture.write("config.toml", std::string("[browser]\n") + column.key + " = " + value + "\n");
        const auto issues = luciole::validateConfigFile(fixture.paths().base);
        TEST_CHECK(issues.size() == 1 && issues.front().key == std::string("browser.") + column.key);
      }
    }
  }

  void testInteractionModes() {
    using A = luciole::ActivationMode;
    using T = luciole::TypingMode;
    using P = luciole::BrowserPreference;
    using S = luciole::AtomicWriteState;
    Fixture fixture;
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(
        config.reload()
        && config.settings().browser.activationMode == A::DoubleClick
        && config.settings().browser.typingMode == T::Search
    );
    const std::string base =
        "[browser]\nactivation_mode = 'single_click'\ntyping_mode = 'typeahead'\nshow_hidden = true\n";
    fixture.write("config.toml", base);
    fixture.write("settings.toml", "[browser]\ngrid_icon_size = 96\n");
    for (const auto activation : {A::SingleClick, A::DoubleClick}) {
      for (const auto typing : {T::Search, T::Filter, T::Typeahead}) {
        const std::array edits{
            luciole::OverrideEdit{P::ActivationMode, activation}, luciole::OverrideEdit{P::TypingMode, typing}
        };
        TEST_CHECK(config.saveOverrides(edits) == S::Durable);
        const auto loaded = luciole::loadSettings(fixture.paths());
        TEST_CHECK(
            loaded
            && loaded->browser.activationMode == activation
            && loaded->browser.typingMode == typing
            && loaded->browser.showHidden
            && loaded->browser.gridIconSize == 96
        );
      }
    }
    const auto saved = read(fixture.paths().overrides);
    for (const auto& bad : std::array{
             luciole::OverrideEdit{P::ActivationMode, static_cast<A>(99)},
             luciole::OverrideEdit{P::TypingMode, static_cast<T>(99)}
         }) {
      TEST_CHECK(
          config.saveOverrides(std::span(&bad, 1)) == S::NotCommitted && read(fixture.paths().overrides) == saved
      );
    }
    const std::array inherit{
        luciole::OverrideEdit{P::ActivationMode, std::nullopt}, luciole::OverrideEdit{P::TypingMode, std::nullopt}
    };
    TEST_CHECK(
        config.saveOverrides(inherit) == S::Durable
        && config.settings().browser.activationMode == A::SingleClick
        && config.settings().browser.typingMode == T::Typeahead
        && read(fixture.paths().base) == base
    );
    const auto lastGood = config.settings();
    for (const auto* key : {"activation_mode", "typing_mode"}) {
      for (const auto* bad : {"true", "1", "[]", "'single'", "'Search'", "'double-click'"}) {
        fixture.write("config.toml", std::string("[browser]\n") + key + " = " + bad + "\n");
        const auto issues = luciole::validateConfigFile(fixture.paths().base);
        TEST_CHECK(
            issues.size() == 1
            && issues.front().key == std::string("browser.") + key
            && !config.reload()
            && config.settings() == lastGood
        );
      }
    }
  }

  void testDetailsColumnWidths() {
    using P = luciole::BrowserPreference;
    using S = luciole::AtomicWriteState;
    constexpr std::array preferences{P::NameColumnWidth,     P::TypeColumnWidth,     P::SizeColumnWidth,
                                     P::ModifiedColumnWidth, P::AccessedColumnWidth, P::CreatedColumnWidth,
                                     P::OwnerColumnWidth,    P::GroupColumnWidth,    P::PermissionsColumnWidth,
                                     P::LocationColumnWidth, P::ItemsColumnWidth};
    Fixture fixture;
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(config.reload() && config.settings().browser.columnWidths == luciole::kDefaultDetailsColumnWidths);
    for (std::size_t index = 0; index < preferences.size(); ++index) {
      const std::string key(luciole::kDetailsColumnWidthKeys[index]);
      const std::string base = "[browser]\n" + key + " = 300\nshow_hidden = true\n";
      fixture.write("config.toml", base);
      fixture.write("settings.toml", "[browser]\ngrid_icon_size = 64\n");
      TEST_CHECK(config.reload() && config.settings().browser.columnWidths[index] == 300);
      for (const int width :
           {luciole::minimumDetailsColumnWidth(index), luciole::maximumDetailsColumnWidth(index),
            luciole::kDefaultDetailsColumnWidths[index]}) {
        const std::array edit{luciole::OverrideEdit{preferences[index], width}};
        TEST_CHECK(config.saveOverrides(edit) == S::Durable);
        const auto loaded = luciole::loadSettings(fixture.paths());
        TEST_CHECK(
            loaded
            && loaded->browser.columnWidths[index] == width
            && loaded->browser.showHidden
            && loaded->browser.gridIconSize == 64
        );
      }
      const auto saved = read(fixture.paths().overrides);
      for (const auto& bad : std::array{
               luciole::OverrideEdit{preferences[index], -1},
               luciole::OverrideEdit{preferences[index], luciole::maximumDetailsColumnWidth(index) + 1}
           }) {
        TEST_CHECK(
            config.saveOverrides(std::span(&bad, 1)) == S::NotCommitted && read(fixture.paths().overrides) == saved
        );
      }
      const std::array inherit{luciole::OverrideEdit{preferences[index], std::nullopt}};
      TEST_CHECK(
          config.saveOverrides(inherit) == S::Durable
          && config.settings().browser.columnWidths[index] == 300
          && !read(fixture.paths().overrides).contains(key)
          && read(fixture.paths().base) == base
      );
      const auto lastGood = config.settings();
      for (const auto* invalid : {"-1", "1", "63", "16385", "9223372036854775807", "true", "160.0", "'160'", "[]"}) {
        fixture.write("config.toml", "[browser]\n" + key + " = " + invalid + "\n");
        const auto issues = luciole::validateConfigFile(fixture.paths().base);
        TEST_CHECK(
            issues.size() == 1
            && issues.front().key == "browser." + key
            && !config.reload()
            && config.settings() == lastGood
        );
      }
      if (index != 0) {
        fixture.write("config.toml", "[browser]\n" + key + " = 0\n");
        TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
      }
    }
  }

  void testDetailsColumnOrder() {
    using Column = luciole::DetailsColumn;
    using Preference = luciole::BrowserPreference;
    using State = luciole::AtomicWriteState;
    Fixture fixture;
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(config.reload() && config.settings().browser.columnOrder == luciole::kDefaultDetailsColumnOrder);
    const luciole::DetailsColumnOrder baseOrder{
        Column::Modified,    Column::Type,       Column::Size,        Column::Accessed,
        Column::Created,     Column::Owner,      Column::Group,       Column::Permissions,
        Column::Location,    Column::Items,      Column::Dimensions,  Column::Duration,
        Column::BitRate,     Column::AudioCodec, Column::VideoCodec,  Column::DatePhotographed,
        Column::Width,       Column::Height,     Column::Orientation, Column::Album,
        Column::Artist,      Column::Genre,      Column::ReleaseYear, Column::Track,
        Column::AspectRatio, Column::ColorSpace, Column::FrameRate,   Column::PixelFormat
    };
    const std::string base = "[browser]\ncolumn_order = ['modified', 'type', 'size']\nshow_size_column = false\n";
    fixture.write("config.toml", base);
    fixture.write("settings.toml", "[browser]\ngrid_icon_size = 64\n");
    TEST_CHECK(config.reload() && config.settings().browser.columnOrder == baseOrder);
    auto order = luciole::kDefaultDetailsColumnOrder;
    do {
      const std::array edit{luciole::OverrideEdit{Preference::ColumnOrder, order}};
      TEST_CHECK(config.saveOverrides(edit) == State::Durable);
      const auto loaded = luciole::loadSettings(fixture.paths());
      TEST_CHECK(
          loaded
          && loaded->browser.columnOrder == order
          && !loaded->browser.columns.size
          && loaded->browser.gridIconSize == 64
      );
    } while (std::ranges::next_permutation(order.begin(), order.begin() + 3).found);
    const auto saved = read(fixture.paths().overrides);
    for (const auto& edit : std::array{
             luciole::OverrideEdit{
                 Preference::ColumnOrder,
                 luciole::DetailsColumnOrder{
                     Column::Type, Column::Type, Column::Size, Column::Accessed, Column::Created, Column::Owner,
                     Column::Group, Column::Permissions, Column::Location, Column::Items
                 }
             },
             luciole::OverrideEdit{
                 Preference::ColumnOrder,
                 luciole::DetailsColumnOrder{Column::Type, Column::Size, static_cast<Column>(99)}
             }
         }) {
      TEST_CHECK(
          config.saveOverrides(std::span(&edit, 1)) == State::NotCommitted && read(fixture.paths().overrides) == saved
      );
    }
    const std::array inherit{luciole::OverrideEdit{Preference::ColumnOrder, std::nullopt}};
    TEST_CHECK(
        config.saveOverrides(inherit) == State::Durable
        && config.settings().browser.columnOrder == baseOrder
        && !read(fixture.paths().overrides).contains("column_order")
        && read(fixture.paths().base) == base
    );
    const auto lastGood = config.settings();
    for (const auto* invalid :
         {"true", "'type'", "[]", "['type', 'size']", "['type', 'size', 'size']", "['name', 'type', 'size']",
          "['Type', 'size', 'modified']", "['type', 'size', 1]", "['type', 'size', 'modified', 'name']"}) {
      fixture.write("config.toml", std::string("[browser]\ncolumn_order = ") + invalid + "\n");
      const auto issues = luciole::validateConfigFile(fixture.paths().base);
      TEST_CHECK(
          issues.size() == 1
          && issues.front().key == "browser.column_order"
          && !config.reload()
          && config.settings() == lastGood
      );
    }
  }

  void testThumbnailSettings() {
    using P = luciole::BrowserPreference;
    Fixture fixture;
    fixture.write(
        "config.toml", "[browser]\nthumbnail_policy = 'all'\nthumbnail_max_file_mib = 128\nthumbnail_cache_mib = 256\n"
    );
    luciole::ConfigService config(fixture.paths());
    TEST_CHECK(
        (config.reload()
         && config.settings().browser.thumbnails == luciole::ThumbnailOptions{luciole::ThumbnailPolicy::All, 128, 256})
    );
    const std::array edits{
        luciole::OverrideEdit{P::ThumbnailPolicy, luciole::ThumbnailPolicy::Never},
        luciole::OverrideEdit{P::ThumbnailMaxFileMib, 512}, luciole::OverrideEdit{P::ThumbnailCacheMib, 512}
    };
    TEST_CHECK(config.saveOverrides(edits) == luciole::AtomicWriteState::Durable);
    const auto loaded = luciole::loadSettings(fixture.paths());
    TEST_CHECK(
        (loaded && loaded->browser.thumbnails == luciole::ThumbnailOptions{luciole::ThumbnailPolicy::Never, 512, 512})
    );
    const std::array reset{
        luciole::OverrideEdit{P::ThumbnailPolicy, std::nullopt},
        luciole::OverrideEdit{P::ThumbnailMaxFileMib, std::nullopt},
        luciole::OverrideEdit{P::ThumbnailCacheMib, std::nullopt}
    };
    TEST_CHECK(
        (config.saveOverrides(reset) == luciole::AtomicWriteState::Durable
         && config.settings().browser.thumbnails == luciole::ThumbnailOptions{luciole::ThumbnailPolicy::All, 128, 256})
    );
    for (const auto* invalid :
         {"thumbnail_policy = true", "thumbnail_policy = 'remote'", "thumbnail_max_file_mib = 0",
          "thumbnail_max_file_mib = 1025", "thumbnail_cache_mib = 15", "thumbnail_cache_mib = 8193",
          "thumbnail_max_file_mib = 1.5"}) {
      fixture.write("config.toml", std::string("[browser]\n") + invalid + "\n");
      TEST_CHECK(!luciole::validateConfigFile(fixture.paths().base).empty());
    }
    fixture.write("config.toml", "");
    for (const auto preference : {P::ThumbnailMaxFileMib, P::ThumbnailCacheMib}) {
      const std::array invalid{luciole::OverrideEdit{preference, -1}};
      TEST_CHECK(config.saveOverrides(invalid) == luciole::AtomicWriteState::NotCommitted);
    }
  }

  void testOverrideSaving() {
    using Preference = luciole::BrowserPreference;
    using State = luciole::AtomicWriteState;
    Fixture fixture;
    fixture.write("base-target.toml", "[browser]\nshow_hidden = false\nsort_by = 'size'\n");
    const auto baseTarget = fixture.directory / "base-target.toml";
    std::filesystem::create_symlink(baseTarget, fixture.paths().base);
    TEST_CHECK(::chmod(baseTarget.c_str(), 0444) == 0);
    const auto baseContent = read(baseTarget);
    luciole::ConfigService first(fixture.paths());
    luciole::ConfigService second(fixture.paths());
    TEST_CHECK(first.reload() && second.reload());
    const std::array show{luciole::OverrideEdit{Preference::ShowHidden, true}};
    const std::array descending{luciole::OverrideEdit{Preference::SortDescending, true}};
    TEST_CHECK(first.saveOverrides(show) == State::Durable && first.settings().browser.showHidden);
    // The second instance still has its earlier cache. Saving another key must
    // reread the sidecar under the lock rather than overwrite the first edit.
    TEST_CHECK(second.saveOverrides(descending) == State::Durable);
    TEST_CHECK(
        second.settings().browser.showHidden
        && second.settings().browser.sort.descending
        && second.settings().browser.sort.field == luciole::SortField::Size
    );
    TEST_CHECK(luciole::validateConfigFile(fixture.paths().overrides).empty());
    const auto saved = read(fixture.paths().overrides);
    TEST_CHECK(second.saveOverrides(descending) == State::Unchanged && read(fixture.paths().overrides) == saved);
    const std::array disable{
        luciole::OverrideEdit{Preference::DirectoriesFirst, false},
        luciole::OverrideEdit{Preference::SortDescending, false},
    };
    TEST_CHECK(
        second.saveOverrides(disable) == State::Durable
        && second.settings().browser.showHidden
        && !second.settings().browser.sort.directoriesFirst
        && !second.settings().browser.sort.descending
    );
    const std::array inherit{luciole::OverrideEdit{Preference::ShowHidden, std::nullopt}};
    TEST_CHECK(second.saveOverrides(inherit) == State::Durable && !second.settings().browser.showHidden);
    TEST_CHECK(!read(fixture.paths().overrides).contains("show_hidden"));
    TEST_CHECK(read(baseTarget) == baseContent && std::filesystem::is_symlink(fixture.paths().base));

    const auto lastGood = second.settings();
    fixture.write("settings.toml", "[browser]\nshow_hidden = 42\n");
    const auto invalid = read(fixture.paths().overrides);
    TEST_CHECK(
        second.saveOverrides(show) == State::NotCommitted
        && second.settings() == lastGood
        && read(fixture.paths().overrides) == invalid
        && !second.issues().empty()
    );
    std::filesystem::remove(fixture.paths().overrides);
    std::filesystem::create_symlink(baseTarget, fixture.paths().overrides);
    TEST_CHECK(second.saveOverrides(show) == State::NotCommitted && read(baseTarget) == baseContent);
    // A writable symlinked settings.toml (dotfiles) is saved at its target and stays a link.
    std::filesystem::remove(fixture.paths().overrides);
    fixture.write("dotfiles-settings.toml", "");
    const auto dotfile = fixture.directory / "dotfiles-settings.toml";
    std::filesystem::create_symlink(dotfile, fixture.paths().overrides);
    TEST_CHECK(second.saveOverrides(show) == State::Durable);
    TEST_CHECK(std::filesystem::is_symlink(fixture.paths().overrides) && read(dotfile).contains("show_hidden = true"));
    std::filesystem::remove(fixture.paths().overrides);
    const std::array invalidEdits{luciole::OverrideEdit{Preference::SortBy, static_cast<luciole::SortField>(99)}};
    TEST_CHECK(
        second.saveOverrides(invalidEdits) == State::NotCommitted && !std::filesystem::exists(fixture.paths().overrides)
    );
    const std::array sort{luciole::OverrideEdit{Preference::SortBy, luciole::SortField::Type}};
    TEST_CHECK(
        second.saveOverrides(sort) == State::Durable && second.settings().browser.sort.field == luciole::SortField::Type
    );
    const std::array grid{luciole::OverrideEdit{Preference::ViewMode, luciole::ViewMode::Grid}};
    TEST_CHECK(second.saveOverrides(grid) == State::Durable);
    luciole::ConfigService reloaded(fixture.paths());
    TEST_CHECK(
        reloaded.reload()
        && reloaded.settings().browser.viewMode == luciole::ViewMode::Grid
        && reloaded.settings().browser.sort.field == luciole::SortField::Type
    );
    const auto gridBytes = read(fixture.paths().overrides);
    const std::array invalidMode{luciole::OverrideEdit{Preference::ViewMode, static_cast<luciole::ViewMode>(99)}};
    TEST_CHECK(
        second.saveOverrides(invalidMode) == State::NotCommitted && read(fixture.paths().overrides) == gridBytes
    );
    const std::array resetView{luciole::OverrideEdit{Preference::ViewMode, std::nullopt}};
    TEST_CHECK(
        second.saveOverrides(resetView) == State::Durable
        && second.settings().browser.viewMode == luciole::ViewMode::List
        && !read(fixture.paths().overrides).contains("view_mode")
    );
    luciole::ConfigService aliased({.base = fixture.paths().base, .overrides = fixture.paths().base});
    TEST_CHECK(aliased.saveOverrides(show) == State::NotCommitted && read(baseTarget) == baseContent);
    Fixture reverseAlias;
    reverseAlias.write("settings.toml", "[browser]\nshow_hidden = false\n");
    const auto aliasedContent = read(reverseAlias.paths().overrides);
    std::filesystem::create_symlink(reverseAlias.paths().overrides, reverseAlias.paths().base);
    luciole::ConfigService sameFile(reverseAlias.paths());
    TEST_CHECK(
        sameFile.saveOverrides(show) == State::NotCommitted && read(reverseAlias.paths().overrides) == aliasedContent
    );

    Fixture invalidBase;
    invalidBase.write("config.toml", "[browser]\nshow_hidden = true\n");
    luciole::ConfigService protectedConfig(invalidBase.paths());
    TEST_CHECK(protectedConfig.saveOverrides(descending) == State::Durable);
    const auto before = read(invalidBase.paths().overrides);
    const auto beforeSettings = protectedConfig.settings();
    invalidBase.write("config.toml", "schema_version = 999\n");
    TEST_CHECK(
        protectedConfig.saveOverrides(sort) == State::NotCommitted
        && protectedConfig.settings() == beforeSettings
        && read(invalidBase.paths().overrides) == before
    );
  }

  void testKeybinds() {
    using K = luciole::KeybindCommand;
    const auto chord = [](std::uint32_t sym, std::uint32_t modifiers) { return luciole::KeybindChord{sym, modifiers}; };
    Fixture fixture;
    luciole::ConfigService service(fixture.paths());
    TEST_CHECK(service.reload());
    const auto& defaults = service.settings().browser.keybinds;
    TEST_CHECK(luciole::keybindConfigValid(defaults));
    TEST_CHECK(!luciole::keybindMatches(defaults, K::MoveDown, XKB_KEY_Down, luciole::KeybindMod::Shift));
    TEST_CHECK(
        luciole::keybindCommands(luciole::KeybindScope::Controls).size()
            + luciole::keybindCommands(luciole::KeybindScope::FileBrowser).size()
            + luciole::keybindCommands(luciole::KeybindScope::TabsAndWindows).size()
        == luciole::kKeybindCommandCount
    );

    TEST_CHECK(luciole::parseKeybindChord("Ctrl+,") == chord(XKB_KEY_comma, luciole::KeybindMod::Ctrl));
    TEST_CHECK(luciole::parseKeybindChord("Ctrl++") == chord(XKB_KEY_plus, luciole::KeybindMod::Ctrl));
    TEST_CHECK(luciole::parseKeybindChord("Shift+Tab") == chord(XKB_KEY_Tab, luciole::KeybindMod::Shift));
    TEST_CHECK(!luciole::parseKeybindChord("Super+G"));
    TEST_CHECK(!luciole::parseKeybindChord("Super_L"));
    TEST_CHECK(!luciole::parseKeybindChord("Ctrl+"));
    TEST_CHECK(luciole::keybindChordLabel(chord(XKB_KEY_comma, luciole::KeybindMod::Ctrl)) == "Ctrl+,");
    TEST_CHECK(luciole::keybindChordLabel(chord(XKB_KEY_plus, luciole::KeybindMod::Ctrl)) == "Ctrl++");
    TEST_CHECK(luciole::keybindChordLabel(chord(XKB_KEY_space, 0)) == "Space");
    TEST_CHECK(luciole::keybindChordLabel(chord(XKB_KEY_Return, 0)) == "Enter");
    TEST_CHECK(luciole::keybindChordLabel(chord(XKB_KEY_Page_Up, 0)) == "Page Up");
    TEST_CHECK(luciole::keybindChordLabel(chord(XKB_KEY_Page_Down, 0)) == "Page Down");
    TEST_CHECK(luciole::keybindChordLabel(chord(XKB_KEY_BackSpace, 0)) == "Backspace");
    TEST_CHECK(luciole::keybindChordLabel(chord(XKB_KEY_ISO_Left_Tab, luciole::KeybindMod::Shift)) == "Shift+Tab");

    TEST_CHECK(luciole::keybindMatches(defaults, K::Copy, XKB_KEY_c, luciole::KeybindMod::Ctrl));
    TEST_CHECK(!luciole::keybindMatches(defaults, K::Copy, XKB_KEY_C, luciole::KeybindMod::Ctrl));
    TEST_CHECK(
        luciole::keybindMatches(
            defaults, K::CreateFolder, XKB_KEY_N, luciole::KeybindMod::Ctrl | luciole::KeybindMod::Shift
        )
    );
    TEST_CHECK(luciole::keybindMatches(defaults, K::FocusPrevious, XKB_KEY_ISO_Left_Tab, luciole::KeybindMod::Shift));
    TEST_CHECK(luciole::keybindMatches(defaults, K::Validate, XKB_KEY_space, 0));
    TEST_CHECK(!luciole::keybindMatches(defaults, K::Validate, XKB_KEY_space, luciole::KeybindMod::Ctrl));

    auto compact = luciole::KeybindConfig{};
    luciole::setKeybindChord(compact, K::Search, 0, std::nullopt);
    TEST_CHECK(compact.chords(K::Search)[0] == chord(XKB_KEY_k, luciole::KeybindMod::Ctrl));
    TEST_CHECK(!compact.chords(K::Search)[1]);
    luciole::setKeybindChord(compact, K::Search, 1, chord(XKB_KEY_g, luciole::KeybindMod::Ctrl));
    TEST_CHECK(compact.chords(K::Search)[1] == chord(XKB_KEY_g, luciole::KeybindMod::Ctrl));

    TEST_CHECK(
        luciole::keybindConflict(defaults, K::Search, 0, chord(XKB_KEY_l, luciole::KeybindMod::Ctrl)) == K::EditLocation
    );
    TEST_CHECK(!luciole::keybindConflict(defaults, K::Search, 0, chord(XKB_KEY_Tab, 0)));
    luciole::setActiveKeybinds(defaults);
    TEST_CHECK(luciole::activeKeybinds() == defaults);
    const auto extended =
        luciole::keybindBestMatch(luciole::keybindMovementCommands(), XKB_KEY_Down, luciole::KeybindMod::Shift);
    TEST_CHECK(extended && extended->command == K::MoveDown && extended->extraModifiers == luciole::KeybindMod::Shift);

    auto barePrintable = defaults;
    luciole::setKeybindChord(barePrintable, K::MoveDown, 0, chord(XKB_KEY_j, 0));
    TEST_CHECK(!luciole::keybindConfigValid(barePrintable));
    auto shiftedPrintable = defaults;
    luciole::setKeybindChord(shiftedPrintable, K::MoveDown, 0, chord(XKB_KEY_j, luciole::KeybindMod::Shift));
    TEST_CHECK(!luciole::keybindConfigValid(shiftedPrintable));
    auto modifiedPrintable = defaults;
    luciole::setKeybindChord(modifiedPrintable, K::MoveDown, 0, chord(XKB_KEY_j, luciole::KeybindMod::Ctrl));
    TEST_CHECK(luciole::keybindConfigValid(modifiedPrintable));
    auto unicodePrintable = defaults;
    luciole::setKeybindChord(unicodePrintable, K::MoveDown, 0, chord(XKB_KEY_eacute, 0));
    TEST_CHECK(!luciole::keybindConfigValid(unicodePrintable));

    auto specific = defaults;
    luciole::setKeybindChord(specific, K::MovePageDown, 0, chord(XKB_KEY_Down, luciole::KeybindMod::Shift));
    luciole::setActiveKeybinds(specific);
    const auto best =
        luciole::keybindBestMatch(luciole::keybindMovementCommands(), XKB_KEY_Down, luciole::KeybindMod::Shift);
    TEST_CHECK(best && best->command == K::MovePageDown && best->extraModifiers == 0);
    luciole::setActiveKeybinds(defaults);

    fixture.write("config.toml", "[browser.keybinds]\nsearch = [\"Ctrl+G\"]\n");
    TEST_CHECK(service.reload());
    const auto& partial = service.settings().browser.keybinds;
    TEST_CHECK(partial.chords(K::Search)[0] == chord(XKB_KEY_g, luciole::KeybindMod::Ctrl));
    TEST_CHECK(!partial.chords(K::Search)[1]);
    TEST_CHECK(partial.chords(K::EditLocation)[0] == chord(XKB_KEY_l, luciole::KeybindMod::Ctrl));

    fixture.write("config.toml", "[browser.keybinds]\nsearch = []\n");
    TEST_CHECK(service.reload());
    const auto& cleared = service.settings().browser.keybinds;
    TEST_CHECK(!cleared.chords(K::Search)[0]);
    TEST_CHECK(cleared.chords(K::EditLocation)[0] == chord(XKB_KEY_l, luciole::KeybindMod::Ctrl));

    // Controls and the file browser can share a chord; the same scope cannot.
    fixture.write("config.toml", "[browser.keybinds]\nsearch = [\"Tab\"]\n");
    TEST_CHECK(service.reload());
    TEST_CHECK(service.settings().browser.keybinds.chords(K::Search)[0] == chord(XKB_KEY_Tab, 0));
    fixture.write("config.toml", "[browser.keybinds]\nedit_location = [\"Ctrl+F\"]\n");
    TEST_CHECK(!service.reload());
    TEST_CHECK(service.settings().browser.keybinds.chords(K::Search)[0] == chord(XKB_KEY_Tab, 0));

    fixture.write("config.toml", "[browser.keybinds]\nsearch = [\"Super+G\"]\n");
    TEST_CHECK(!service.reload());
    fixture.write("config.toml", "[browser.keybinds]\nmove_down = [\"j\"]\n");
    TEST_CHECK(!service.reload());
    fixture.write("config.toml", "[browser.keybinds]\nunknown_command = [\"Ctrl+G\"]\n");
    TEST_CHECK(!service.reload());
    fixture.write(
        "config.toml", "[browser.keybinds]\nsearch = [\"Ctrl+G\", \"Ctrl+H\", \"Ctrl+J\", \"Ctrl+N\", \"Ctrl+M\"]\n"
    );
    TEST_CHECK(!service.reload());

    fixture.write("config.toml", "[browser]\n");
    TEST_CHECK(service.reload());
    auto edited = service.settings().browser.keybinds;
    luciole::setKeybindChord(edited, K::Search, 0, chord(XKB_KEY_g, luciole::KeybindMod::Ctrl));
    const std::array edit{luciole::OverrideEdit{luciole::BrowserPreference::Keybinds, edited}};
    TEST_CHECK(service.saveOverrides(edit) == luciole::AtomicWriteState::Durable);
    luciole::ConfigService reloaded(fixture.paths());
    TEST_CHECK(reloaded.reload());
    TEST_CHECK(
        reloaded.settings().browser.keybinds.chords(K::Search)[0] == chord(XKB_KEY_g, luciole::KeybindMod::Ctrl)
    );
    TEST_CHECK(
        reloaded.settings().browser.keybinds.chords(K::Search)[1] == chord(XKB_KEY_k, luciole::KeybindMod::Ctrl)
    );
    const auto saved = read(fixture.paths().overrides);
    TEST_CHECK(saved.contains("[browser.keybinds]"));
    TEST_CHECK(saved.contains("search"));
    TEST_CHECK(!saved.contains("cancel"));

    const auto inherit = luciole::inheritAllPreferences();
    TEST_CHECK(reloaded.saveOverrides(inherit) == luciole::AtomicWriteState::Durable);
    TEST_CHECK(reloaded.reload());
    TEST_CHECK(
        reloaded.settings().browser.keybinds.chords(K::Search)[0] == chord(XKB_KEY_f, luciole::KeybindMod::Ctrl)
    );

    Fixture inheritedFixture;
    inheritedFixture.write("config.toml", "[browser.keybinds]\nsearch = [\"Ctrl+G\"]\n");
    luciole::ConfigService inheritedService(inheritedFixture.paths());
    TEST_CHECK(inheritedService.reload());
    const auto builtin = luciole::KeybindConfig{};
    const std::array inheritedEdit{luciole::OverrideEdit{luciole::BrowserPreference::Keybinds, builtin}};
    TEST_CHECK(inheritedService.saveOverrides(inheritedEdit) == luciole::AtomicWriteState::Durable);
    const auto inheritedSaved = read(inheritedFixture.paths().overrides);
    TEST_CHECK(inheritedSaved.contains("search"));
    luciole::ConfigService inheritedReloaded(inheritedFixture.paths());
    TEST_CHECK(inheritedReloaded.reload());
    TEST_CHECK(
        inheritedReloaded.settings().browser.keybinds.chords(K::Search)[0]
        == chord(XKB_KEY_f, luciole::KeybindMod::Ctrl)
    );
    TEST_CHECK(
        inheritedReloaded.settings().browser.keybinds.chords(K::Search)[1]
        == chord(XKB_KEY_k, luciole::KeybindMod::Ctrl)
    );

    Fixture layeredFixture;
    layeredFixture.write("config.toml", "[browser.keybinds]\nsearch = [\"Ctrl+G\"]\n");
    layeredFixture.write("settings.toml", "[browser.keybinds]\ncut = [\"Alt+X\"]\n");
    luciole::ConfigService layeredService(layeredFixture.paths());
    TEST_CHECK(layeredService.reload());
    TEST_CHECK(
        layeredService.settings().browser.keybinds.chords(K::Search)[0] == chord(XKB_KEY_g, luciole::KeybindMod::Ctrl)
    );
    TEST_CHECK(
        layeredService.settings().browser.keybinds.chords(K::Cut)[0] == chord(XKB_KEY_x, luciole::KeybindMod::Alt)
    );
    const std::array unrelatedEdit{luciole::OverrideEdit{luciole::BrowserPreference::ShowHidden, true}};
    TEST_CHECK(layeredService.saveOverrides(unrelatedEdit) == luciole::AtomicWriteState::Durable);
    const auto layeredSaved = read(layeredFixture.paths().overrides);
    TEST_CHECK(layeredSaved.contains("cut"));
    TEST_CHECK(!layeredSaved.contains("search"));
    TEST_CHECK(layeredService.reload());
    TEST_CHECK(
        layeredService.settings().browser.keybinds.chords(K::Search)[0] == chord(XKB_KEY_g, luciole::KeybindMod::Ctrl)
    );
    TEST_CHECK(
        layeredService.settings().browser.keybinds.chords(K::Cut)[0] == chord(XKB_KEY_x, luciole::KeybindMod::Alt)
    );
  }
  void testFolderAndClipboardKeybinds() {
    using K = luciole::KeybindCommand;
    const std::array commands{K::CopyTargetPath,  K::CopyTargetUri,       K::OpenInOtherPane,
                              K::OpenInNewWindow, K::AdministratorAccess, K::ContainingFolder};
    const std::array replacements{"Ctrl+Alt+P", "Ctrl+Alt+I", "Ctrl+Alt+O", "Ctrl+Alt+Y", "Ctrl+Alt+M", "Alt+O"};
    Fixture fixture;
    luciole::ConfigService service(fixture.paths());
    TEST_CHECK(service.reload());
    auto edited = service.settings().browser.keybinds;
    for (std::size_t i = 0; i < commands.size(); ++i) {
      TEST_CHECK(luciole::keybindCommandFromKey(luciole::keybindCommandKey(commands[i])) == commands[i]);
      luciole::setKeybindChord(edited, commands[i], 0, luciole::parseKeybindChord(replacements[i]));
    }
    TEST_CHECK(luciole::keybindConfigValid(edited));
    const std::array edit{luciole::OverrideEdit{luciole::BrowserPreference::Keybinds, edited}};
    TEST_CHECK(service.saveOverrides(edit) == luciole::AtomicWriteState::Durable);
    luciole::ConfigService restored(fixture.paths());
    TEST_CHECK(restored.reload());
    for (std::size_t i = 0; i < commands.size(); ++i) {
      TEST_CHECK(
          restored.settings().browser.keybinds.chords(commands[i])[0] == luciole::parseKeybindChord(replacements[i])
      );
      luciole::setKeybindChord(edited, commands[i], 0, std::nullopt);
    }
    const std::array clear{luciole::OverrideEdit{luciole::BrowserPreference::Keybinds, edited}};
    TEST_CHECK(restored.saveOverrides(clear) == luciole::AtomicWriteState::Durable);
    luciole::ConfigService disabled(fixture.paths());
    TEST_CHECK(disabled.reload());
    for (const auto command : commands) {
      TEST_CHECK(!disabled.settings().browser.keybinds.chords(command)[0]);
    }
    TEST_CHECK(disabled.settings().browser.keybinds.chords(K::Copy)[0] == luciole::parseKeybindChord("Ctrl+C"));
    auto conflict = luciole::KeybindConfig{};
    luciole::setKeybindChord(conflict, K::CopyTargetPath, 0, luciole::parseKeybindChord("Ctrl+Alt+U"));
    TEST_CHECK(!luciole::keybindConfigValid(conflict));
    TEST_CHECK(
        luciole::keybindConflict(conflict, K::CopyTargetPath, 0, *conflict.chords(K::CopyTargetPath)[0])
        == K::CopyTargetUri
    );
    conflict = luciole::KeybindConfig{};
    luciole::setKeybindChord(conflict, K::OpenInOtherPane, 0, luciole::parseKeybindChord("Shift+Return"));
    TEST_CHECK(!luciole::keybindConfigValid(conflict));
  }

  void testShortcutDefaultsYieldToSavedBindings() {
    using K = luciole::KeybindCommand;
    constexpr auto table = "[browser.keybinds]\n";
    const std::array defaults{
        std::pair{K::CopyTargetPath, "Ctrl+Alt+C"},
        std::pair{K::CopyTargetUri, "Ctrl+Alt+U"},
        std::pair{K::OpenInOtherPane, "Ctrl+Alt+Return"},
        std::pair{K::OpenInNewWindow, "Shift+Return"},
        std::pair{K::AdministratorAccess, "Alt+Shift+Return"},
        std::pair{K::ContainingFolder, "Ctrl+Alt+O"}
    };
    for (const auto& [command, spec] : defaults) {
      const auto custom = std::format("{}search = [\"{}\"]\n", table, spec);
      for (const auto* layer : {"config.toml", "settings.toml"}) {
        Fixture fixture;
        fixture.write(layer, custom);
        luciole::ConfigService service(fixture.paths());
        TEST_CHECK(service.reload());
        const auto& config = service.settings().browser.keybinds;
        TEST_CHECK(config.chords(K::Search).front() == luciole::parseKeybindChord(spec));
        TEST_CHECK(luciole::keybindShortcutLabel(config, command).empty());
        const std::array edit{luciole::OverrideEdit{luciole::BrowserPreference::ShowHidden, true}};
        TEST_CHECK(service.saveOverrides(edit) == luciole::AtomicWriteState::Durable);
        TEST_CHECK(!read(fixture.paths().overrides).contains(luciole::keybindCommandKey(command)));
        TEST_CHECK(service.reload());
        TEST_CHECK(!service.settings().browser.keybinds.chords(command).front());
      }
    }

    Fixture fixture;
    fixture.write("config.toml", "[browser.keybinds]\nsearch = [\"Ctrl+Alt+C\"]\n");
    luciole::ConfigService service(fixture.paths());
    TEST_CHECK(service.reload());
    auto edited = service.settings().browser.keybinds;
    luciole::setKeybindChord(edited, K::Search, 0, luciole::parseKeybindChord("Ctrl+F"));
    const std::array edit{luciole::OverrideEdit{luciole::BrowserPreference::Keybinds, edited}};
    TEST_CHECK(service.saveOverrides(edit) == luciole::AtomicWriteState::Durable);
    TEST_CHECK(service.reload());
    TEST_CHECK(luciole::keybindShortcutLabel(service.settings().browser.keybinds, K::CopyTargetPath) == "Ctrl+Alt+C");

    Fixture pinned;
    luciole::ConfigService pinnedService(pinned.paths());
    TEST_CHECK(pinnedService.reload());
    auto pinnedKeys = pinnedService.settings().browser.keybinds;
    luciole::setKeybindChord(pinnedKeys, K::CopyTargetPath, 0, luciole::parseKeybindChord("Ctrl+Alt+C"));
    const std::array pin{luciole::OverrideEdit{luciole::BrowserPreference::Keybinds, pinnedKeys}};
    TEST_CHECK(pinnedService.saveOverrides(pin) == luciole::AtomicWriteState::Durable);
    TEST_CHECK(read(pinned.paths().overrides).contains("copy_target_path"));
    pinned.write("config.toml", "[browser.keybinds]\nsearch = [\"Ctrl+Alt+C\"]\n");
    TEST_CHECK(!pinnedService.reload());

    // The literal default is still an explicit binding, even across configuration layers.
    fixture.write("config.toml", "[browser.keybinds]\ncopy_target_path = [\"Ctrl+Alt+C\"]\n");
    fixture.write("settings.toml", "[browser.keybinds]\nsearch = [\"Ctrl+Alt+C\"]\n");
    TEST_CHECK(!service.reload());
    fixture.write("config.toml", "[browser.keybinds]\nsearch = [\"Ctrl+Alt+C\"]\n");
    fixture.write("settings.toml", "[browser.keybinds]\ncopy_target_path = [\"Ctrl+Alt+C\"]\n");
    TEST_CHECK(!service.reload());
    fixture.write("settings.toml", "[browser.keybinds]\ncopy_target_path = []\nsearch = [\"Ctrl+F\"]\n");
    TEST_CHECK(service.reload());
    TEST_CHECK(!service.settings().browser.keybinds.chords(K::CopyTargetPath).front());
  }

  void testStaleKeybindEditDoesNotWriteConflicts() {
    using K = luciole::KeybindCommand;
    Fixture fixture;
    constexpr auto overrides = "[browser]\nshow_hidden = true\n";
    fixture.write("config.toml", "[browser.keybinds]\nsearch = [\"Ctrl+Alt+C\"]\n");
    fixture.write("settings.toml", overrides);
    luciole::ConfigService service(fixture.paths());
    TEST_CHECK(service.reload());
    auto edited = service.settings().browser.keybinds;
    luciole::setKeybindChord(edited, K::Rename, 0, luciole::parseKeybindChord("Alt+R"));
    const std::array edit{luciole::OverrideEdit{luciole::BrowserPreference::Keybinds, edited}};

    fixture.write("config.toml", "[browser.keybinds]\ncopy_target_path = [\"Ctrl+Alt+C\"]\n");
    TEST_CHECK(service.saveOverrides(edit) == luciole::AtomicWriteState::NotCommitted);
    TEST_CHECK(read(fixture.paths().overrides) == overrides);
    TEST_CHECK(service.reload());
    TEST_CHECK(luciole::keybindShortcutLabel(service.settings().browser.keybinds, K::CopyTargetPath) == "Ctrl+Alt+C");
  }

} // namespace

int main() {
  try {
    testBackgroundOpacity();
    testTerminalCommand();
    testBooleanPreferences();
    testEnumPreferences();
    testNumberPreferences();
    testBackupPreference();
    testSchemaAndDiagnostics();
    testPresentationSettings();
    testUnknownSettings();
    testLayersAndReload();
    testFilesAndLimits();
    testGridIconSize();
    testRowIconSizes();
    testFolderSizeLimit();
    testSidebarWidth();
    testToolbarOrder();
    testMoveToolbarItem();
    testPreviewVisibility();
    testDetailsColumnVisibility();
    testDetailsColumnOrder();
    testDetailsColumnWidths();
    testInteractionModes();
    testThumbnailSettings();
    testKeybinds();
    testFolderAndClipboardKeybinds();
    testShortcutDefaultsYieldToSavedBindings();
    testStaleKeybindEditDoesNotWriteConflicts();
    testOverrideSaving();
    std::println("settings checks passed");
    return 0;
  } catch (const std::exception& error) {
    std::println(stderr, "settings test: {}", error.what());
    return 1;
  }
}
