#include "recovery/report.h"

#include "app/build_info.h"
#include "core/log.h"
#include "util/file_utils.h"

#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <glib.h>
#include <glib/gstdio.h>
#include <print>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>

namespace pollen::desktop::recovery {
  namespace {
    constexpr std::size_t kMaxLogBytes = 64 * 1024;

    void rotate(int dir, const char* from, const char* to) {
      if (::renameat(dir, from, dir, to) != 0 && errno != ENOENT) {
        throw std::system_error(errno, std::generic_category(), "Cannot rotate Desktop failure reports");
      }
    }
  } // namespace

  void recordFailure(std::string_view start, pid_t pid, int status, int failures) {
    const auto run = logRun(start, pid);
    if (run.empty()) {
      throw std::invalid_argument("Invalid Desktop start time");
    }
    const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
    const auto report = std::format(
        "Pollen Desktop {}\nExited: {:%F %T} UTC\nPID: {}\nWait status: {}\nRecent failures: {}\n\n{}",
        build_info::displayVersion(), now, pid, status, failures, recentLogLines(run, kMaxLogBytes)
    );

    const auto path = std::filesystem::path(FileUtils::stateDir()) / "crashes";
    if (!path.is_absolute()) {
      throw std::runtime_error("No Desktop state directory");
    }
    std::filesystem::create_directories(path.parent_path());
    if (::mkdir(path.c_str(), 0700) != 0 && errno != EEXIST) {
      throw std::system_error(errno, std::generic_category(), "Cannot create Desktop report directory");
    }
    g_autofd int dir = ::open(path.c_str(), O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    struct stat info{};
    if (dir < 0 || ::fstat(dir, &info) != 0 || info.st_uid != getuid() || ::fchmod(dir, 0700) != 0) {
      throw std::runtime_error("Cannot secure Desktop report directory");
    }
    if (::flock(dir, LOCK_EX | LOCK_NB) != 0) {
      throw std::system_error(errno, std::generic_category(), "Cannot lock Desktop report directory");
    }

    // Keep the previous three reports if writing the new one fails (test_reports).
    g_autoptr(GError) error = nullptr;
    if (!g_file_set_contents_full(
            (path / "pending").c_str(), report.data(), static_cast<gssize>(report.size()),
            G_FILE_SET_CONTENTS_CONSISTENT, 0600, &error
        )) {
      throw std::runtime_error(error->message);
    }
    rotate(dir, "desktop-2.txt", "desktop-3.txt");
    rotate(dir, "desktop-1.txt", "desktop-2.txt");
    if (::renameat(dir, "pending", dir, "desktop-1.txt") != 0) {
      throw std::system_error(errno, std::generic_category(), "Cannot publish Desktop failure report");
    }
    std::println(stderr, "pollen-session: Desktop failure report saved to {}/desktop-1.txt", path.string());
  }
} // namespace pollen::desktop::recovery
