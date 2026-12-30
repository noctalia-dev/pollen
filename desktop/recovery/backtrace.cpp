#include "recovery/backtrace.h"

#include "core/application_identity.h"
#include "core/deferred_call.h"
#include "core/demangle.h"
#include "system/process/process.h"
#include "util/string_utils.h"

#include <charconv>
#include <chrono>
#include <csignal>
#include <format>
#include <glib.h>
#include <nlohmann/json.hpp>
#include <system_error>
#include <unistd.h>
#include <utility>
#include <vector>

namespace pollen::desktop::recovery {
  namespace {
    bool canDumpCore(int signal) {
      switch (signal) {
      case SIGABRT:
      case SIGBUS:
      case SIGFPE:
      case SIGILL:
      case SIGQUIT:
      case SIGSEGV:
      case SIGSYS:
      case SIGTRAP:
      case SIGXCPU:
      case SIGXFSZ:
        return true;
      default:
        return false;
      }
    }

    template <typename T> bool number(std::string_view text, T& value) {
      if (text.empty()) {
        return false;
      }
      const auto* end = text.data() + text.size();
      const auto parsed = std::from_chars(text.data(), end, value);
      return parsed.ec == std::errc{} && parsed.ptr == end && value > 0;
    }

    std::string_view field(const nlohmann::json& entry, const char* key) {
      const auto it = entry.find(key);
      return it != entry.end() && it->is_string() ? std::string_view(it->get_ref<const std::string&>())
                                                  : std::string_view{};
    }

    std::string frames(std::string_view message, std::string_view tid) {
      // Only accept systemd-coredump's numbered frames. Its message also
      // contains unrelated metadata and other threads (testBacktrace).
      g_autoptr(GRegex) pattern = g_regex_new(
          R"(^#([0-9]{1,3}) +0x[0-9a-fA-F]+ +([a-zA-Z0-9_.$@+-]+|n/a) )"
          R"(\((?:/.*/|/)?([a-zA-Z0-9_+.-]{1,128}|n/a) \+ (0x[0-9a-fA-F]{1,16})\)$)",
          G_REGEX_DEFAULT, G_REGEX_MATCH_DEFAULT, nullptr
      );
      bool selected = false;
      std::string result;
      for (int count = 0; !message.empty() && count < 32;) {
        const auto end = message.find('\n');
        const auto line = StringUtils::trimView(message.substr(0, end));
        message.remove_prefix(end == message.npos ? message.size() : end + 1);
        if (!selected) {
          constexpr std::string_view prefix = "Stack trace of thread ";
          if (line.starts_with(prefix) && line.ends_with(':')) {
            const auto thread = line.substr(prefix.size(), line.size() - prefix.size() - 1);
            int id = 0;
            selected = number(thread, id) && (tid.empty() || tid == thread);
          }
          continue;
        }
        g_autoptr(GMatchInfo) match = nullptr;
        if (line.empty()
            || line.size() > 4096
            || !g_regex_match_full(
                pattern, line.data(), static_cast<gssize>(line.size()), 0, G_REGEX_MATCH_DEFAULT, &match, nullptr
            )) {
          break;
        }
        g_autofree char* index = g_match_info_fetch(match, 1);
        if (std::to_string(count) != index) {
          break;
        }
        g_autofree char* symbol = g_match_info_fetch(match, 2);
        g_autofree char* module = g_match_info_fetch(match, 3);
        g_autofree char* offset = g_match_info_fetch(match, 4);
        std::string name = symbol;
        if (name.starts_with("_Z") && name.size() <= 256) {
          name = demangle(symbol);
        }
        if (name.size() > 256) {
          name = name.substr(0, 253) + "...";
        }
        result += std::format("#{}  {} ({} + {})\n", count, name, module, offset);
        ++count;
      }
      return result;
    }
  } // namespace

  std::optional<Crash> identifyCrash(std::string_view report) {
    const auto boundary = report.find("\n\n");
    if (!report.starts_with("Pollen Desktop ") || boundary == report.npos || boundary > 1024) {
      return std::nullopt;
    }
    // Match only the exit details written by recordFailure, never log lines.
    g_autoptr(GRegex) pattern = g_regex_new(
        R"(\nStarted: ([0-9-]{10} [0-9:]{8}) UTC\nExited: ([0-9-]{10} [0-9:]{8}) UTC)"
        R"(\nPID: ([0-9]+)\nWait status: ([0-9]+)\nRecent failures: [0-9]+$)",
        G_REGEX_RAW, G_REGEX_MATCH_DEFAULT, nullptr
    );
    g_autoptr(GMatchInfo) match = nullptr;
    if (!g_regex_match_full(
            pattern, report.data(), static_cast<gssize>(boundary), 0, G_REGEX_MATCH_DEFAULT, &match, nullptr
        )) {
      return std::nullopt;
    }
    g_autofree char* pid = g_match_info_fetch(match, 3);
    g_autofree char* status = g_match_info_fetch(match, 4);
    Crash crash{};
    int code = 0;
    if (!number(pid, crash.pid) || !number(status, code) || !canDumpCore(code - 128)) {
      return std::nullopt;
    }
    crash.signal = code - 128;
    g_autoptr(GTimeZone) utc = g_time_zone_new_utc();
    g_autofree char* start = g_match_info_fetch(match, 1);
    g_autofree char* exit = g_match_info_fetch(match, 2);
    g_autoptr(GDateTime) started = g_date_time_new_from_iso8601(start, utc);
    g_autoptr(GDateTime) exited = g_date_time_new_from_iso8601(exit, utc);
    if (!started || !exited || g_date_time_compare(started, exited) > 0) {
      return std::nullopt;
    }
    crash.started = g_date_time_to_unix(started);
    crash.exited = g_date_time_to_unix(exited);
    return crash;
  }

  std::string extractBacktrace(const Crash& crash, std::string_view journal) {
    // journalctl writes one JSON object per line. Reject ambiguous results.
    const auto entry = nlohmann::json::parse(journal, nullptr, false);
    if (!entry.is_object()
        || field(entry, "COREDUMP_PID") != std::to_string(crash.pid)
        || field(entry, "COREDUMP_UID") != std::to_string(getuid())
        || field(entry, "COREDUMP_SIGNAL") != std::to_string(crash.signal)) {
      return {};
    }
    const auto exe = field(entry, "COREDUMP_EXE");
    const auto& name = applicationIdentity().name;
    if (!exe.starts_with('/') || (!exe.ends_with("/" + name) && !exe.ends_with("/." + name + "-wrapped"))) {
      return {};
    }
    // The journal entry may arrive after Desktop has restarted. Compare the
    // time of the crash itself, in microseconds, to the failed run.
    std::int64_t timestamp = 0;
    if (!number(field(entry, "COREDUMP_TIMESTAMP"), timestamp)
        || timestamp / G_USEC_PER_SEC < crash.started
        || timestamp / G_USEC_PER_SEC > crash.exited) {
      return {};
    }
    const auto tid = field(entry, "COREDUMP_TID");
    if (entry.contains("COREDUMP_TID") && tid.empty()) {
      return {};
    }
    return frames(field(entry, "MESSAGE"), tid);
  }

  BacktraceLookup::~BacktraceLookup() { m_cancel->store(true); }

  void BacktraceLookup::request(const Crash& crash, std::function<void(std::string_view)> onReady) {
    std::vector<std::string> args{
        "journalctl", "--quiet", "--no-pager", "--output=json", "--all", "--lines=2",
        "--output-fields=COREDUMP_PID,COREDUMP_UID,COREDUMP_SIGNAL,COREDUMP_EXE,COREDUMP_TIMESTAMP,COREDUMP_TID,"
        "MESSAGE",
        // Allow five minutes for the system to finish writing the stack.
        std::format("--since=@{}", crash.started), std::format("--until=@{}", crash.exited + 300),
        "MESSAGE_ID=fc2e22bc6ee647b6b90729ab34a250b1", std::format("COREDUMP_UID={}", getuid()),
        std::format("COREDUMP_PID={}", crash.pid), std::format("COREDUMP_SIGNAL={}", crash.signal)
    };
    try {
      m_workers.emplace_back([crash, args = std::move(args), onReady = std::move(onReady), cancel = m_cancel] mutable {
        const auto result = process::runSync(
            args, {.timeout = std::chrono::seconds(2), .maxOutputBytes = 1024 * 1024, .cancel = cancel}
        );
        if (!result || result.outTruncated || cancel->load()) {
          return;
        }
        auto trace = extractBacktrace(crash, result.out);
        if (!trace.empty()) {
          DeferredCall::callLater([onReady = std::move(onReady), trace = std::move(trace), cancel] {
            if (!cancel->load()) {
              onReady(trace);
            }
          });
        }
      });
    } catch (const std::system_error&) {
      // The report remains usable if the worker cannot start.
    }
  }
} // namespace pollen::desktop::recovery
