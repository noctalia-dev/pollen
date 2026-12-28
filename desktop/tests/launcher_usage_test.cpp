#include "core/application_identity.h"
#include "launcher/usage_tracker.h"
#include "test_check.h"

#include <cstdlib>
#include <filesystem>
#include <string>

int main() {
  setApplicationIdentity({.name = "pollen-desktop", .envPrefix = "POLLEN_DESKTOP"});
  std::string dir = (std::filesystem::temp_directory_path() / "pollen-usage-XXXXXX").string();
  TEST_CHECK(mkdtemp(dir.data()) != nullptr);
  setenv("POLLEN_DESKTOP_STATE_HOME", dir.c_str(), 1);

  {
    UsageTracker usage;
    usage.record("apps", "editor", true);
    usage.record("apps", "editor", false);
    usage.record("apps", "browser", false);
  }

  // With usage sorting off, activations reach the saved recent list but not the saved counts.
  UsageTracker saved;
  TEST_CHECK(saved.getCount("apps", "editor") == 1);
  TEST_CHECK(saved.getCount("apps", "browser") == 0);
  TEST_CHECK(saved.getRecentlyUsedCount("apps") == 2);
  TEST_CHECK(saved.getRecentlyUsedIndex("apps", "browser") > saved.getRecentlyUsedIndex("apps", "editor"));

  std::filesystem::remove_all(dir);
}
