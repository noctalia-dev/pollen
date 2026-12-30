#include "app/shell_identity.h"
#include "pollen_recovery.h"
#include "prompt/loop.h"
#include "recovery/dialog.h"
#include "recovery/report.h"
#include "recovery/restart.h"
#include "recovery/watch.h"
#include "wayland/wayland_connection.h"

#include <clocale>
#include <glib-unix.h>
#include <limits>
#include <memory>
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

  int waitForRestart(bool pluginsSkipped) {
    bool retry = false;
    RestartListener listener([&] { retry = true; });
    WaylandConnection connection;
    if (!connection.connect()) {
      throw std::runtime_error("Cannot connect to Wayland");
    }
    std::unique_ptr<Dialog> dialog;
    try {
      dialog = std::make_unique<Dialog>(connection, pluginsSkipped ? Problem::StoppedWithoutPlugins : Problem::Stopped);
    } catch (const std::exception& e) {
      std::println(stderr, "Cannot show Desktop recovery: {}", e.what());
    }

    const auto source = g_unix_fd_add(
        listener.fd(), G_IO_IN,
        [](int, GIOCondition, gpointer data) -> gboolean {
          static_cast<RestartListener*>(data)->acceptRequest();
          return G_SOURCE_CONTINUE;
        },
        &listener
    );
    pollen::desktop::prompt::run(connection, [&] {
      if (dialog && dialog->choice() == Choice::Dismiss) {
        // Release the panel and GPU resources. Keep listening for a manual retry until logout.
        dialog.reset();
      }
      return !retry && (!dialog || dialog->choice() == Choice::Waiting);
    });
    g_source_remove(source);
    if (retry || (dialog && dialog->choice() == Choice::Restart)) {
      return 0;
    }
    return dialog && dialog->choice() == Choice::RestartWithoutPlugins ? POLLEN_RESTART_WITHOUT_PLUGINS : 1;
  }
} // namespace

int main(int argc, char** argv) {
  try {
    if (argc == 6 && std::string_view(argv[1]) == "--record") {
      setApplicationIdentity(shellApplicationIdentity());
      recordFailure(argv[2], positiveNumber(argv[3]), positiveNumber(argv[4], 255), positiveNumber(argv[5]));
      return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == "--restart") {
      requestRestart();
      return 0;
    }
    if (argc == 2 && std::string_view(argv[1]) == kWatchOption) {
      watchDesktop();
      return 0;
    }
    std::setlocale(LC_ALL, "");
    setApplicationIdentity(shellApplicationIdentity());
    if (argc == 2 && std::string_view(argv[1]) == kPromptOption) {
      return askToRestart() ? POLLEN_RESTART_DESKTOP : 0;
    }
    return argc == 1 ? waitForRestart(takeSkipPlugins()) : 2;
  } catch (const std::exception& e) {
    std::println(stderr, "pollen-session: {}", e.what());
    return 1;
  }
}
