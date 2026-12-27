#include "test_check.h"
#include "theme/community_template_cache.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <map>
#include <string>

void testCommunityCache() {
  using namespace pollen::desktop::theme;
  namespace fs = std::filesystem;
  auto pattern = (fs::temp_directory_path() / "pollen-community-XXXXXX").string();
  TEST_CHECK(::mkdtemp(pattern.data()));
  const fs::path root(pattern);
  std::map<std::string, std::string> files{
      {"README.md", "example"},
      {"theme", "first"},
      {"styles/theme", "theme"},
      {"template.toml", R"([catalog.test]
name = "Test"
category = "system"
[templates.one]
input_path = "theme"
output_path = "$XDG_CONFIG_HOME/example"
reload = {command = ["example", "reload"]}
)"},
  };
  const auto inventory = [&] {
    CommunityApp app{.id = "test", .category = "system"};
    for (const auto& [name, body] : files) {
      auto* digest = g_compute_checksum_for_string(G_CHECKSUM_MD5, body.c_str(), -1);
      app.files.push_back({name, digest});
      g_free(digest);
    }
    return app;
  };
  CommunityTemplateCache cache(root);
  const auto first = inventory();
  TEST_CHECK(cache.install(first, files));
  const auto original = cache.manifest("test").parent_path();
  TEST_CHECK((fs::status(original / "styles/theme").permissions() & fs::perms::owner_exec) == fs::perms::none);
  files["template.toml"] += "post_hook='true'\n";
  TEST_CHECK(!cache.install(inventory(), files));
  files["template.toml"].erase(files["template.toml"].find("post_hook"));
  files["theme"] = "second";
  const auto second = inventory();
  files["theme"] = "corrupt";
  TEST_CHECK(!cache.install(second, files));
  TEST_CHECK(CommunityTemplateCache(root).current(first));
  files["theme"] = "second";
  TEST_CHECK(cache.install(second, files));
  std::string text;
  std::ifstream(original / "theme") >> text;
  TEST_CHECK(text == "first");
  CommunityTemplateCache offline(root);
  TEST_CHECK(offline.current(second) && !fs::exists(original));
  const auto active = offline.manifest("test").parent_path();
  std::ifstream(active / "theme") >> text;
  TEST_CHECK(text == "second");
  fs::rename(active / "styles", root / "outside");
  fs::create_directory_symlink(root / "outside", active / "styles");
  TEST_CHECK(CommunityTemplateCache(root).manifest("test").empty());
  fs::remove_all(root);
}
