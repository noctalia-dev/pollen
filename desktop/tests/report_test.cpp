#include "app/build_info.h"
#include "app/shell_identity.h"
#include "recovery/backtrace.h"
#include "recovery/controller.h"
#include "recovery/diagnostics.h"
#include "recovery/report.h"
#include "test_check.h"

#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <glib/gstdio.h>
#include <nlohmann/json.hpp>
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

  void testBacktrace() {
    const std::string header =
        "Pollen Desktop 0.1.0\nLast activity: Rendering surfaces\n"
        "Started: 1970-01-01 00:01:40 UTC\nExited: 1970-01-01 00:01:42 UTC\nPID: 42\nWait status: ";
    const std::string end = "\nRecent failures: 1\n\nLog entry\n";
    const auto report = header + "134" + end;
    const auto crash = identifyCrash(report);
    TEST_CHECK(crash && crash->started == 100 && crash->exited == 102 && crash->pid == 42 && crash->signal == SIGABRT);
    TEST_CHECK(!identifyCrash(header + "137" + end));
    TEST_CHECK(!identifyCrash(header + "1" + end));
    TEST_CHECK(!identifyCrash("Pollen Desktop 0.1.0\n\n" + report));
    TEST_CHECK(!identifyCrash(std::string(report).replace(report.find("01:40"), 5, "01:43")));

    // The main thread need not be the one that crashed. Keep only the selected
    // stack and never export the raw message, absolute addresses or module paths.
    const nlohmann::json entry{
        {"COREDUMP_UID", std::to_string(getuid())},
        {"COREDUMP_PID", "42"},
        {"COREDUMP_SIGNAL", "6"},
        {"COREDUMP_EXE", "/usr/bin/pollen-desktop"},
        {"COREDUMP_TIMESTAMP", "102999999"},
        {"COREDUMP_TID", "55"},
        {"MESSAGE",
         "Private metadata\nStack trace of thread 42:\n#0  0x123 other (libc.so + 0x1)\n\n"
         "Stack trace of thread 55:\n  #0  0xabc _ZN11Application3runEv (/home/private/pollen-desktop + 0x23)\n"
         "#1  0xdef abort (libc.so.6 + 0x1a)\n#3  0xffff unrelated (other + 0x2)\nPrivate metadata\n"}
    };
    const std::string expected = "#0  Application::run() (pollen-desktop + 0x23)\n#1  abort (libc.so.6 + 0x1a)\n";
    TEST_CHECK(extractBacktrace(*crash, entry.dump()) == expected);
    Report displayed{report, crash};
    displayed.addBacktrace(expected);
    TEST_CHECK(displayed.text.ends_with("\n\nNative backtrace\n" + expected + "\nLog entry\n"));
    auto wrapped = entry;
    wrapped["COREDUMP_EXE"] = "/nix/store/example/bin/.pollen-desktop-wrapped";
    TEST_CHECK(extractBacktrace(*crash, wrapped.dump()) == expected);
    wrapped.erase("COREDUMP_TID");
    TEST_CHECK(extractBacktrace(*crash, wrapped.dump()) == "#0  other (libc.so + 0x1)\n");

    std::string stack = "Stack trace of thread 55:\n";
    for (int i = 0; i < 40; ++i) {
      stack += "#" + std::to_string(i) + "  0xabc n/a (pollen-desktop + 0x34)\n";
    }
    auto deep = entry;
    deep["MESSAGE"] = stack;
    TEST_CHECK(extractBacktrace(*crash, deep.dump()).ends_with("#31  n/a (pollen-desktop + 0x34)\n"));

    const auto reject = [&](const char* key, const nlohmann::json& value) {
      auto changed = entry;
      changed[key] = value;
      TEST_CHECK(extractBacktrace(*crash, changed.dump()).empty());
    };
    reject("COREDUMP_PID", "142");
    reject("COREDUMP_UID", std::to_string(getuid() + 1));
    reject("COREDUMP_SIGNAL", "11");
    reject("COREDUMP_EXE", "/usr/bin/other-pollen-desktop");
    reject("COREDUMP_TIMESTAMP", "99999999");
    reject("COREDUMP_TIMESTAMP", "103000000");
    reject("COREDUMP_TID", "100");
    reject("COREDUMP_TID", nullptr);
    reject("MESSAGE", "Stack trace of thread 55:\n#0  0xabcd /home/private (module + 0x23)\n");
    TEST_CHECK(extractBacktrace(*crash, entry.dump() + "\n" + entry.dump()).empty());
    TEST_CHECK(extractBacktrace(*crash, "{").empty());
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
  testBacktrace();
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
  TEST_CHECK(reports.incomplete && reports.newestFirst.size() == 1 && reports.newestFirst.front().text == "new\uFFFD");

  fs::remove(second);
  fs::remove(third);
  fs::rename(first, second);
  std::ofstream(first) << "latest";
  fs::permissions(first, fs::perms::owner_read);
  const auto updated = readReports();
  TEST_CHECK(
      updated.newestFirst.size() == 2
      && updated.newestFirst.front().text == "latest"
      && updated.newestFirst.back().text == "new\uFFFD"
  );
  TEST_CHECK(reports.newestFirst.front().text == "new\uFFFD");
  fs::permissions(first, fs::perms::owner_write, fs::perm_options::add);
  std::ofstream(first) << "old report\nSSID=Personal network\npath=/home/test/private.txt\n"
                          "caldav account work: calendar 'Client meetings' failed to load\n";
  const auto filtered = readReports().newestFirst.front().text;
  TEST_CHECK(filtered == "old report\nSSID= [hidden]\npath=[path]\ncaldav account [hidden]\n");
  TEST_CHECK(fs::file_size(first) > filtered.size());
  fs::permissions(first, fs::perms::others_read, fs::perm_options::add);
  TEST_CHECK(readReports().newestFirst.size() == 1);
  fs::permissions(dir, fs::perms::others_read, fs::perm_options::add);
  TEST_CHECK(readReports().newestFirst.empty());
  testReportExport(temp);
  fs::remove_all(temp);
}
