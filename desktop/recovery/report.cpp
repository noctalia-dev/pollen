#include "recovery/report.h"

#include "app/build_info.h"
#include "core/log.h"
#include "recovery/diagnostics.h"
#include "util/file_utils.h"

#include <array>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <gio/gio.h>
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
    constexpr std::array kSlots{"desktop-1.txt", "desktop-2.txt", "desktop-3.txt"};

    // Apply the same filter to new reports and older, unfiltered snapshots. Never
    // fall back to the original text if filtering fails (test_report_privacy).
    std::string filter(std::string_view bytes) {
      g_autofree char* text = g_utf8_make_valid(bytes.data(), static_cast<gssize>(bytes.size()));
      const auto replace = [&](const char* pattern, const char* replacement) {
        g_autoptr(GRegex) regex = g_regex_new(pattern, G_REGEX_CASELESS, G_REGEX_MATCH_DEFAULT, nullptr);
        auto* result =
            regex ? g_regex_replace(regex, text, -1, 0, replacement, G_REGEX_MATCH_DEFAULT, nullptr) : nullptr;
        if (!result) {
          throw std::runtime_error("Cannot filter Desktop report");
        }
        g_free(text);
        text = result;
      };
      replace(R"([\x00-\x08\x0b-\x1f\x7f\p{Cf}])", "");
      // These values can contain spaces, quotes or more arguments. Suppress
      // the rest of the line rather than guessing where a value ends.
      replace(
          R"((\b(?:password|passwd|passphrase|secret|(?:access|refresh|api|auth)?[_-]?token|api[_-]?key|authorization)"
          R"(|ssid|cookie|client_secret|private_key|vpn name|ActivateConnection\(vpn\) failed name)["']?\h*[:=])"
          R"(|command failed(?: to launch)?:|(?:connect|forget)(?: dispatch)? failed for\b|RequestPassphrase path=)"
          R"(|\b(?:caldav|calendar|ics|vdir|google|for) account\b|\b(?:caldav|for) calendar\b)"
          R"(|\bvdir collection\b|\biCalendar (?:parsing was cancelled|recurrence expansion exceeded the work limit) for\b)"
          R"(|\bThe (?:URL for|file)(?= [^\n]* (?:returned|contains) an invalid ICS calendar))[^\n]*)",
          R"(\1 [hidden])"
      );
      replace(R"(\b(?:https?|file|ftp|smb)://[^\s]+)", "[url]");
      replace(
          R"(\b[\w.+-]{1,64}@[\w.-]+|\b(?:\d{1,3}\.){3}\d{1,3}\b|(?<![\w:])(?:[\da-f]{0,4}:){3,7}[\da-f]{0,4}(?![\w:]))",
          "[address]"
      );
      g_autofree char* home = g_regex_escape_string(g_get_home_dir(), -1);
      const auto paths = std::format(R"((?:{}|/(?:home|var/home|root|tmp|mnt|media|run/(?:user|media)))/[^\n]*)", home);
      replace(paths.c_str(), "[path]");
      for (const auto* name : {g_get_user_name(), g_get_real_name(), g_get_host_name()}) {
        if (name && *name) {
          g_autofree char* escaped = g_regex_escape_string(name, -1);
          replace(std::format(R"((?<!\w){}(?!\w))", escaped).c_str(), "***");
        }
      }
      return text;
    }

    std::filesystem::path reportDirectory() {
      const auto path = std::filesystem::path(FileUtils::stateDir()) / "crashes";
      if (!path.is_absolute()) {
        throw std::runtime_error("No Desktop state directory");
      }
      return path;
    }

    void rotate(int dir, const char* from, const char* to) {
      if (::renameat(dir, from, dir, to) != 0 && errno != ENOENT) {
        throw std::system_error(errno, std::generic_category(), "Cannot rotate Desktop failure reports");
      }
    }
  } // namespace

  void recordFailure(std::string_view start, pid_t pid, int status, int failures) {
    const auto run = logRun(start, pid);
    std::chrono::seconds::rep seconds = 0;
    if (run.empty()
        || std::from_chars(start.data(), start.data() + start.size(), seconds).ec != std::errc{}
        || seconds > 253402300799LL) { // Last UTC second of year 9999.
      throw std::invalid_argument("Invalid Desktop start time");
    }
    const std::chrono::sys_seconds started{std::chrono::seconds{seconds}};
    const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
    auto header = takeDiagnostics(run, status);
    if (header.empty()) {
      header = std::format("Pollen Desktop {}\n", build_info::displayVersion());
    }
    auto log = filter(recentLogLines(run, kMaxLogBytes));
    if (log.size() > kMaxLogBytes) {
      const auto end = log.find('\n', log.size() - kMaxLogBytes - 1);
      log.erase(0, end == std::string::npos ? log.size() : end + 1);
    }
    const auto report = std::format(
        "{}Started: {:%F %T} UTC\nExited: {:%F %T} UTC\nPID: {}\nWait status: {}\nRecent failures: {}\n\n{}", header,
        started, now, pid, status, failures, log
    );

    const auto path = reportDirectory();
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
    for (auto i = kSlots.size() - 1; i > 0; --i) {
      rotate(dir, kSlots[i - 1], kSlots[i]);
    }
    if (::renameat(dir, "pending", dir, kSlots.front()) != 0) {
      throw std::system_error(errno, std::generic_category(), "Cannot publish Desktop failure report");
    }
    std::println(stderr, "pollen-session: Desktop failure report saved to {}/{}", path.string(), kSlots.front());
  }

  Reports readReports() {
    g_autofd int dir = ::open(reportDirectory().c_str(), O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (dir < 0 && errno == ENOENT) {
      return {};
    }
    struct stat info{};
    if (dir < 0 || ::fstat(dir, &info) != 0 || info.st_uid != getuid() || (info.st_mode & 0077) != 0) {
      return {.incomplete = true};
    }

    Reports reports;
    // Keep a private snapshot for preview and export. Never hold the writer's
    // lock while the user is reading a report.
    for (const auto* name : kSlots) {
      g_autofd int file = ::openat(dir, name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
      if (file < 0 && errno == ENOENT) {
        continue;
      }
      constexpr auto maxSize = kMaxLogBytes + 1024; // Allow room for the exit details.
      if (file < 0
          || ::fstat(file, &info) != 0
          || !S_ISREG(info.st_mode)
          || info.st_uid != getuid()
          || (info.st_mode & 0077) != 0
          || info.st_size <= 0
          || info.st_size > static_cast<off_t>(maxSize)) {
        reports.incomplete = true;
        continue;
      }
      std::string bytes(static_cast<std::size_t>(info.st_size), '\0');
      if (::read(file, bytes.data(), bytes.size()) != info.st_size) {
        reports.incomplete = true;
        continue;
      }
      reports.newestFirst.push_back({filter(bytes), identifyCrash(bytes)});
    }
    return reports;
  }

  void Report::addBacktrace(std::string_view trace) {
    const auto boundary = text.find("\n\n");
    if (boundary != text.npos && !trace.empty()) {
      text.insert(boundary + 2, "Native backtrace\n" + filter(trace) + "\n");
    }
  }

  std::filesystem::path saveReport(const std::filesystem::path& directory, std::string_view text) {
    if (!directory.is_absolute() || text.empty()) {
      throw std::invalid_argument("Invalid Desktop report destination or contents");
    }
    // Exports are private new files, even in a shared folder (testReportExport).
    for (int copy = 1; copy <= 1000; ++copy) {
      const auto path = directory / (copy == 1 ? "pollen-desktop.txt" : std::format("pollen-desktop ({}).txt", copy));
      g_autoptr(GFile) file = g_file_new_for_path(path.c_str());
      g_autoptr(GError) error = nullptr;
      g_autoptr(GFileOutputStream) output = g_file_create(file, G_FILE_CREATE_PRIVATE, nullptr, &error);
      if (!output) {
        if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_EXISTS)) {
          continue;
        }
        throw std::runtime_error(error->message);
      }
      if (!g_output_stream_write_all(G_OUTPUT_STREAM(output), text.data(), text.size(), nullptr, nullptr, &error)
          || !g_output_stream_close(G_OUTPUT_STREAM(output), nullptr, &error)) {
        g_file_delete(file, nullptr, nullptr); // Best effort cleanup of the incomplete copy.
        throw std::runtime_error(error->message);
      }
      return path;
    }
    throw std::runtime_error("Too many Desktop reports in this folder");
  }
} // namespace pollen::desktop::recovery
