#include "app/shell_identity.h"
#include "pollen_recovery.h"
#include "prompt/loop.h"
#include "recovery/diagnostics.h"
#include "recovery/dialog.h"
#include "recovery/environment.h"
#include "recovery/report.h"
#include "recovery/restart.h"
#include "recovery/viewer.h"
#include "recovery/watch.h"
#include "wayland/clipboard.h"
#include "wayland/wayland_connection.h"

#include <clocale>
#include <csignal>
#include <glib-unix.h>
#include <limits>
#include <print>
#include <stdexcept>
#include <string_view>

namespace {
  using namespace pollen::desktop::recovery;

  int positiveNumber(const char* text, int maximum = std::numeric_limits<int>::max()) {
    guint64 value = 0;
    if (!g_ascii_string_to_unsigned(text, 10, 1, static_cast<guint64>(maximum), &value, nullptr)) {
      throw std::invalid_argument("Invalid Desktop failure details");
    }
    return static_cast<int>(value);
  }

  int runRecovery(bool reportsOnly) {
    std::signal(SIGPIPE, SIG_IGN);
    bool retry = false;
    WaylandConnection connection;
    if (!connection.connect()) {
      throw std::runtime_error("Cannot connect to Wayland");
    }
    if (reportsOnly) {
      Viewer::run(connection, true, retry);
      return 0;
    }

    const auto problem = takeSkipPlugins() ? Problem::StoppedWithoutPlugins : Problem::Stopped;
    RestartListener listener([&] { retry = true; });
    const auto source = g_unix_fd_add(
        listener.fd(), G_IO_IN,
        [](int, GIOCondition, gpointer data) -> gboolean {
          static_cast<RestartListener*>(data)->acceptRequest();
          return G_SOURCE_CONTINUE;
        },
        &listener
    );
    auto& clipboard = connection.extension<pollen::Clipboard>();
    auto choice = Choice::Waiting;
    while (!retry) {
      try {
        Dialog dialog(connection, problem);
        pollen::desktop::prompt::run(
            connection, [&] { return !retry && dialog.choice() == Choice::Waiting; }, nullptr, &clipboard
        );
        choice = dialog.choice();
      } catch (const std::exception& e) {
        std::println(stderr, "Cannot show Desktop recovery: {}", e.what());
        choice = Choice::Dismiss;
      }
      if (retry || choice != Choice::Reports) {
        break;
      }
      try {
        Viewer::run(connection, false, retry);
      } catch (const std::exception& e) {
        std::println(stderr, "Cannot show Desktop reports: {}", e.what());
      }
    }
    if (!retry && choice == Choice::Dismiss) {
      // Release the panel and GPU resources. Keep listening for a manual retry until logout.
      pollen::desktop::prompt::run(connection, [&] { return !retry; }, nullptr, &clipboard);
    }
    g_source_remove(source);
    if (retry || choice == Choice::Restart) {
      return 0;
    }
    return choice == Choice::RestartWithoutPlugins ? POLLEN_RESTART_WITHOUT_PLUGINS : 1;
  }
} // namespace

int main(int argc, char** argv) {
  try {
    if (argc == 4 && std::string_view(argv[1]) == "--discard") {
      // The session ended before a failed Desktop could remove its snapshot.
      takeDiagnostics(logRun(argv[2], positiveNumber(argv[3])), 0);
      return 0;
    }
    if (argc == 6 && std::string_view(argv[1]) == "--record") {
      setApplicationIdentity(shellApplicationIdentity());
      recordFailure(argv[2], positiveNumber(argv[3]), positiveNumber(argv[4], 255), positiveNumber(argv[5]));
      return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--restart") {
      requestRestart();
      return 0;
    }
    if ((argc == 3 || (argc == 4 && std::string_view(argv[3]) == kMonitorOption))
        && std::string_view(argv[1]) == kWatchOption) {
      watchDesktop(positiveNumber(argv[2]), argc == 4);
      return 0;
    }
    std::setlocale(LC_ALL, "");
    setApplicationIdentity(shellApplicationIdentity());
    if (argc == 2 && std::string_view(argv[1]) == kPromptOption) {
      return askToRestart() ? POLLEN_RESTART_DESKTOP : 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == POLLEN_DESKTOP_REPORTS) {
      return runRecovery(true);
    }
    return argc == 1 ? runRecovery(false) : 2;
  } catch (const std::exception& e) {
    std::println(stderr, "pollen-session: {}", e.what());
    return 1;
  }
}
