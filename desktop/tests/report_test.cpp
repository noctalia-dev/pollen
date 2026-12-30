#include "app/shell_identity.h"
#include "recovery/report.h"
#include "test_check.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <string>
#include <sys/stat.h>

namespace {
  namespace fs = std::filesystem;
  using namespace pollen::desktop::recovery;

  void testReportExport(const fs::path& directory) {
    const auto first = saveReport(directory, "first");
    fs::create_symlink(first, directory / "pollen-desktop (2).txt");
    const auto second = saveReport(directory, "second");
    TEST_CHECK(fs::is_regular_file(second) && !fs::is_symlink(second));
    TEST_CHECK(fs::status(second).permissions() == (fs::perms::owner_read | fs::perms::owner_write));
    std::string contents;
    TEST_CHECK(std::getline(std::ifstream(first), contents) && contents == "first");
    TEST_CHECK(std::getline(std::ifstream(second), contents) && contents == "second");
  }
} // namespace

int main() {
  setApplicationIdentity(shellApplicationIdentity());
  g_autofree char* temp = g_dir_make_tmp("pollen-reports-XXXXXX", nullptr);
  TEST_CHECK(temp);
  TEST_CHECK(setenv("POLLEN_DESKTOP_STATE_HOME", temp, 1) == 0);
  const auto dir = fs::path(temp) / "pollen/crashes";
  auto reports = readReports();
  TEST_CHECK(!reports.incomplete && reports.newestFirst.empty() && !fs::exists(dir));

  fs::create_directories(dir);
  fs::permissions(dir, fs::perms::owner_all);
  const auto first = dir / "desktop-1.txt";
  const auto second = dir / "desktop-2.txt";
  const auto third = dir / "desktop-3.txt";
  std::ofstream(first) << "new\xff";
  fs::permissions(first, fs::perms::owner_read);
  fs::create_symlink(first, second);
  TEST_CHECK(::mkfifo(third.c_str(), 0600) == 0);
  reports = readReports();
  TEST_CHECK(reports.incomplete && reports.newestFirst == std::vector<std::string>{"new\uFFFD"});

  fs::remove(second);
  fs::remove(third);
  fs::rename(first, second);
  std::ofstream(first) << "latest";
  fs::permissions(first, fs::perms::owner_read);
  TEST_CHECK(readReports().newestFirst == (std::vector<std::string>{"latest", "new\uFFFD"}));
  TEST_CHECK(reports.newestFirst.front() == "new\uFFFD");
  fs::permissions(first, fs::perms::owner_write, fs::perm_options::add);
  std::ofstream(first) << "old report\nSSID=Personal network\npath=/home/test/private.txt\n";
  const auto filtered = readReports().newestFirst.front();
  TEST_CHECK(filtered == "old report\nSSID= [hidden]\npath=[path]\n");
  TEST_CHECK(fs::file_size(first) > filtered.size());
  fs::permissions(first, fs::perms::others_read, fs::perm_options::add);
  TEST_CHECK(readReports().newestFirst.size() == 1);
  fs::permissions(dir, fs::perms::others_read, fs::perm_options::add);
  TEST_CHECK(readReports().newestFirst.empty());
  testReportExport(temp);
  fs::remove_all(temp);
}
