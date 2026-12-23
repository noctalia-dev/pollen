#include "core/application_identity.h"
#include "features/apps/associations.h"
#include "features/apps/startup.h"
#include "i18n/i18n.h"
#include "test_check.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <gio/gio.h>

namespace {
  using namespace pollen;
  namespace fs = std::filesystem;

  void install(const fs::path& directory, const char* id, const char* name, const char* types, bool visible = true) {
    std::ofstream out(directory / id);
    out
        << "[Desktop Entry]\nType=Application\nName="
        << name
        << "\nExec=true %U\nIcon=test-app\nMimeType="
        << types
        << "\nNoDisplay="
        << (visible ? "false" : "true")
        << '\n';
    out.close();
    TEST_CHECK(out.good());
  }

  void checkHandler(const char* type, std::string_view expected) {
    g_autoptr(GAppInfo) app = g_app_info_get_default_for_type(type, false);
    TEST_CHECK(app && g_app_info_get_id(app) == expected);
  }

  constexpr auto startupFile = "pollen test's $(example).desktop";

  void startupApps(const fs::path& directory) {
    const startup::Picker apps;
    const auto matches = apps.matches("  POLLEN startup  ");
    TEST_CHECK(matches.size() == 1);
    const auto& choice = *matches.front();
    TEST_CHECK(choice.app.id == startupFile && choice.app.icon == "test-app");
    TEST_CHECK(apps.matches("$(example)") == matches);
    TEST_CHECK(apps.matches("hidden.desktop").empty());
    const auto args = StringUtils::splitShellWords(choice.command);
    TEST_CHECK(args && *args == (StringList{"gio", "launch", (directory / startupFile).string()}));
    TEST_CHECK(apps.application(choice.command) == &choice.app);
    TEST_CHECK(!apps.application(choice.command + " && echo more"));
    TEST_CHECK(!apps.application("gio launch '/missing/application.desktop'"));
    TEST_CHECK(startup::Picker({choice.command}).matches("pollen startup").empty());
    TEST_CHECK(!startup::Command{}.valid());
    TEST_CHECK(!startup::Command{.text = " \t\n"}.valid());
    TEST_CHECK(!startup::Command{.text = std::string("a\0b", 3)}.valid());
    TEST_CHECK(startup::Command{.text = "  echo \"$HOME\"\necho ready  "}.valid());
  }
} // namespace

int main() {
  g_autofree char* home = g_dir_make_tmp("pollen-default-apps-XXXXXX", nullptr);
  TEST_CHECK(home);
  const fs::path root(home);
  for (const auto* key :
       {"HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME",
        "XDG_DATA_DIRS", "XDG_CONFIG_DIRS"}) {
    const auto path = root / key;
    fs::create_directory(path);
    TEST_CHECK(g_setenv(key, path.c_str(), true));
  }
  const auto dir = root / "XDG_DATA_HOME" / "applications";
  fs::create_directory(dir);
  const auto mime = root / "XDG_DATA_HOME" / "mime";
  fs::create_directory(mime);
  std::ofstream(mime / "globs2") << "50:application/x-pollen-project:*.pollenproj\n";
  const char* mimeDirs[] = {mime.c_str(), nullptr};
  g_content_type_set_mime_dirs(mimeDirs);
  constexpr auto browserTypes = "x-scheme-handler/http;x-scheme-handler/https;";
  install(dir, "web.desktop", "Web", browserTypes);
  install(dir, "alt.desktop", "Alternative", browserTypes);
  install(dir, "http.desktop", "HTTP only", "x-scheme-handler/http;");
  install(dir, "hidden.desktop", "Hidden", browserTypes, false);
  install(
      dir, "reader.desktop", "Reader", "text/plain;application/x-pollen-project;image/png;application/pdf;video/mp4;"
  );
  install(dir, "files.desktop", "Files", "inode/directory;");
  install(dir, "mail.desktop", "Mail", "x-scheme-handler/mailto;");
  install(dir, startupFile, "Pollen Startup", "");
  std::ofstream(root / "XDG_CONFIG_HOME" / "mimeapps.list")
      << "[Default Applications]\nx-scheme-handler/http=http.desktop;\nx-scheme-handler/https=web.desktop;\n";

  setApplicationIdentity({.name = "pollen-settings", .envPrefix = "POLLEN_SETTINGS"});
  i18n::Service::instance().init("en");
  startupApps(dir);
  const auto& browser = setting("defaults.browser").association;
  const auto choices = apps::candidates(browser);
  const auto alt = std::ranges::find(choices, "alt.desktop", &apps::Application::id);
  const auto web = std::ranges::find(choices, "web.desktop", &apps::Application::id);
  TEST_CHECK(alt < web && web != choices.end());
  TEST_CHECK(web->name == "Web" && web->icon == "test-app");
  TEST_CHECK(!std::ranges::contains(choices, "http.desktop", &apps::Application::id));
  TEST_CHECK(!std::ranges::contains(choices, "hidden.desktop", &apps::Application::id));
  const StringList unknown = {"x-scheme-handler/pollen-no-such-scheme"};
  TEST_CHECK(apps::candidates(unknown).empty());
  TEST_CHECK(std::holds_alternative<std::monostate>(apps::current(unknown)));
  TEST_CHECK(std::holds_alternative<apps::DifferentDefaults>(apps::current(browser)));
  for (const auto* id : {"http.desktop", "reader.desktop", "hidden.desktop", "missing.desktop"}) {
    TEST_CHECK(apps::setDefault(browser, id) == std::unexpected(apps::Error::Unavailable));
  }
  checkHandler("x-scheme-handler/http", "http.desktop");
  checkHandler("x-scheme-handler/https", "web.desktop");
  TEST_CHECK(apps::setDefault(browser, "alt.desktop"));
  checkHandler("x-scheme-handler/http", "alt.desktop");
  checkHandler("x-scheme-handler/https", "alt.desktop");
  TEST_CHECK(std::get<apps::Application>(apps::current(browser)).name == "Alternative");

  for (const auto& [key, type, id] : {
           std::array{"defaults.email", "x-scheme-handler/mailto", "mail.desktop"},
           std::array{"defaults.file_manager", "inode/directory", "files.desktop"},
           std::array{"defaults.text", "text/plain", "reader.desktop"},
           std::array{"defaults.image", "image/png", "reader.desktop"},
           std::array{"defaults.pdf", "application/pdf", "reader.desktop"},
           std::array{"defaults.video", "video/mp4", "reader.desktop"},
       }) {
    const auto& field = setting(key).association;
    TEST_CHECK(apps::setDefault(field, id));
    checkHandler(type, id);
  }
  checkHandler("x-scheme-handler/https", "alt.desktop");
  apps::TypePicker picker;
  TEST_CHECK(!std::ranges::contains(picker.types, "x-scheme-handler/http", &apps::Type::id));
  TEST_CHECK(!std::ranges::contains(picker.types, "x-scheme-handler/https", &apps::Type::id));
  TEST_CHECK(std::ranges::contains(picker.types, "x-scheme-handler/mailto", &apps::Type::id));
  const auto found = picker.matches("POLLEN-PROJECT");
  TEST_CHECK(found.size() == 1 && found.front()->id == "application/x-pollen-project");
  TEST_CHECK(picker.matches(".pollenproj") == found);
  TEST_CHECK(picker.matches("pollenproj") == found);
  TEST_CHECK(apps::setDefault(StringList{found.front()->id}, "reader.desktop"));
  checkHandler("application/x-pollen-project", "reader.desktop");
  checkHandler("x-scheme-handler/http", "alt.desktop");
  checkHandler("x-scheme-handler/https", "alt.desktop");
  fs::remove_all(root);
}
