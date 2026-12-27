#include "fs/session/folder_monitor.h"

#include "fs/background_job.h"
#include "fs/gio_interop.h"
#include "i18n/i18n.h"

#include <utility>

namespace {
  luciole::FileError unsupported(const char* message) {
    return {.kind = luciole::FileErrorKind::Unsupported, .message = i18n::tr(message)};
  }
} // namespace

std::optional<luciole::FileError> luciole::FolderMonitor::start(const Location& location) {
  if (pending()) {
    return std::nullopt;
  }
  if (location.isNetworkDiscovery() || location.isRecent() || location.isTrash()) {
    startProvider(location);
    return std::nullopt;
  }
  const auto file = gioFile(location);
  if (g_file_is_native(file.get()) == FALSE) {
    return unsupported("location.monitor.remote-unsupported");
  }
  GError* error = nullptr;
  m_monitor.reset(g_file_monitor_directory(file.get(), G_FILE_MONITOR_WATCH_MOVES, nullptr, &error));
  if (const GErrorPtr owned(error); owned) {
    return fileError(*owned);
  }
  connect();
  return std::nullopt;
}

// Attaching to a provider can block, so it happens on a worker.
void luciole::FolderMonitor::startProvider(const Location& location) {
  const auto token = m_pending.emplace();
  runJob<GioPtr<GFileMonitor>>(
      token,
      [file = gioFile(location), token] {
        GError* error = nullptr;
        GioPtr<GFileMonitor> result(
            g_file_monitor_directory(file.get(), G_FILE_MONITOR_WATCH_MOVES, gioCancellable(token), &error)
        );
        if (const GErrorPtr owned(error); owned) {
          throw FileErrorException(fileError(*owned));
        }
        return result;
      },
      [this, token, location](JobResult<GioPtr<GFileMonitor>> result) {
        // The destructor cancels, so `this` is alive when the token is not cancelled.
        if (token.cancelled()) {
          if (result && *result) {
            g_file_monitor_cancel(result->get());
          }
          return;
        }
        m_pending.reset();
        if (result && *result) {
          m_monitor = std::move(*result);
          connect();
          m_host.monitorStarted(std::nullopt);
        } else if (!result && result.error().kind != FileErrorKind::Unsupported) {
          m_host.monitorStarted(std::move(result.error()));
        } else {
          m_host.monitorStarted(unsupported(
              location.isRecent()      ? "location.monitor.recent-unsupported"
                  : location.isTrash() ? "location.monitor.trash-refresh"
                                       : "location.monitor.network-unsupported"
          ));
        }
      }
  );
}

void luciole::FolderMonitor::connect() {
  g_signal_connect(
      m_monitor.get(), "changed",
      G_CALLBACK(+[](GFileMonitor*, GFile* file, GFile* other, GFileMonitorEvent event, gpointer data) {
        static_cast<FolderMonitor*>(data)->m_host.monitorChanged(file, other, event);
      }),
      this
  );
}

void luciole::FolderMonitor::stop() {
  if (m_pending) {
    m_pending->cancel();
    m_pending.reset();
  }
  if (m_monitor) {
    g_signal_handlers_disconnect_by_data(m_monitor.get(), this);
    g_file_monitor_cancel(m_monitor.get());
    m_monitor.reset();
  }
}
