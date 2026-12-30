#include "app/build_info.h"
#include "app/shell_identity.h"
#include "recovery/controller.h"
#include "recovery/diagnostics.h"
#include "recovery/report.h"
#include "test_check.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <glib/gstdio.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {
  namespace fs = std::filesystem;
  using namespace pollen::desktop::recovery;

  void testRecoveryLifecycle(const fs::path& runtime) {
    fs::create_directory(runtime);
    TEST_CHECK(setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1) == 0);
    TEST_CHECK(setenv("POLLEN_DESKTOP_LOG_RUN", "invalid", 1) == 0);
    TEST_CHECK(setenv("POLLEN_DESKTOP_SKIP_PLUGINS", "1", 1) == 0);
    TEST_CHECK(setenv("POLLEN_DESKTOP_RECOVERY", "/unused", 1) == 0);
    {
      RecoveryController standalone;
      TEST_CHECK(!standalone.skipPlugins() && fs::is_empty(runtime));
      TEST_CHECK(!std::getenv("POLLEN_DESKTOP_LOG_RUN"));
      TEST_CHECK(!std::getenv("POLLEN_DESKTOP_SKIP_PLUGINS"));
      TEST_CHECK(!std::getenv("POLLEN_DESKTOP_RECOVERY"));
    }

    TEST_CHECK(setenv("POLLEN_DESKTOP_LOG_RUN", "100", 1) == 0);
    TEST_CHECK(setenv("POLLEN_DESKTOP_SKIP_PLUGINS", "1", 1) == 0);
    {
      RecoveryController failed;
      TEST_CHECK(failed.skipPlugins());
      failed.stopMonitoring();
      TEST_CHECK(failed.finish(EXIT_FAILURE) == EXIT_FAILURE);
    }
    TEST_CHECK(takeDiagnostics(logRun("100", getpid()), EXIT_FAILURE).contains("Plugins: Temporarily disabled"));

    TEST_CHECK(setenv("POLLEN_DESKTOP_LOG_RUN", "101", 1) == 0);
    RecoveryController clean;
    TEST_CHECK(!clean.skipPlugins() && !fs::is_empty(runtime));
    TEST_CHECK(clean.finish(EXIT_SUCCESS) == EXIT_SUCCESS);
    TEST_CHECK(fs::is_empty(runtime));
  }

  void testRunDiagnostics(const fs::path& runtime) {
    fs::create_directory(runtime);
    TEST_CHECK(setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1) == 0);
    const auto run = logRun("100", getpid());
    {
      RunDiagnostics diagnostics(run, true);
      diagnostics.enter(Activity::WaylandDispatch);
      diagnostics.enter(Activity::Render);
      diagnostics.enter(Activity::Render);
      g_autofd int fd = diagnostics.takeMonitorFd();
      TEST_CHECK(fd >= 0);
      struct stat info{};
      TEST_CHECK(::fstat(fd, &info) == 0 && (info.st_mode & 0777) == 0600);
      markUnresponsive(fd, std::chrono::seconds(46));
    }
    TEST_CHECK(takeDiagnostics(logRun("101", getpid()), 137).empty());
    const auto text = takeDiagnostics(run, 137);
    TEST_CHECK(text.starts_with("Pollen Desktop " + pollen::desktop::build_info::displayVersion() + "\n"));
    TEST_CHECK(text.contains("Restart requested after 46 s"));
    TEST_CHECK(text.contains("Last activity: Rendering surfaces"));
    TEST_CHECK(text.contains("Previous activity: Dispatching Wayland events"));
    TEST_CHECK(text.contains("Plugins: Temporarily disabled"));
    TEST_CHECK(takeDiagnostics(run, 137).empty());
    TEST_CHECK(fs::is_empty(runtime));

    // The same status can be an unrelated kill or an explicit exit.
    {
      RunDiagnostics diagnostics(run, false);
      diagnostics.enter(Activity::Poll);
    }
    const auto unrelated = takeDiagnostics(run, 137);
    TEST_CHECK(!unrelated.contains("Restart requested") && unrelated.contains("Waiting for events"));
    TEST_CHECK(fs::is_empty(runtime));

    // Ignore a replaced file, even one the right size.
    {
      RunDiagnostics diagnostics(run, false);
    }
    const auto path = fs::directory_iterator(runtime)->path();
    const auto size = fs::file_size(path);
    std::ofstream(path) << std::string(size, 'x');
    TEST_CHECK(takeDiagnostics(run, 137).empty() && fs::file_size(path) == size);
    const auto other = runtime / "other";
    fs::rename(path, other);
    fs::create_symlink(other, path);
    TEST_CHECK(takeDiagnostics(run, 137).empty() && fs::is_symlink(path));
  }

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
  TEST_CHECK(setenv("XDG_CACHE_HOME", temp, 1) == 0);
  testRecoveryLifecycle(fs::path(temp) / "controller");
  testRunDiagnostics(fs::path(temp) / "runtime");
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
