#pragma once

#include "fs/cancel_token.h"
#include "fs/file_error.h"
#include "fs/gio_ptr.h"
#include "fs/location.h"

#include <gio/gio.h>
#include <optional>

namespace luciole {
  class FolderMonitorHost {
  public:
    // Both may stop or destroy the monitor.
    virtual void monitorChanged(GFile* file, GFile* other, GFileMonitorEvent event) = 0;
    // A provider's monitor started after start() returned, or failed to.
    virtual void monitorStarted(std::optional<FileError> error) = 0;

  protected:
    ~FolderMonitorHost() = default;
  };

  // Reports live changes in one folder, from the OS or from the folder's provider. Main thread only.
  class FolderMonitor {
  public:
    explicit FolderMonitor(FolderMonitorHost& host) : m_host(host) {}
    ~FolderMonitor() { stop(); }
    FolderMonitor(const FolderMonitor&) = delete;
    FolderMonitor& operator=(const FolderMonitor&) = delete;

    bool active() const { return m_monitor != nullptr; }
    // A provider is still attaching its monitor.
    bool pending() const { return m_pending.has_value(); }
    // Returns why the folder cannot be monitored. Does nothing while pending.
    std::optional<FileError> start(const Location& location);
    void stop();

  private:
    void startProvider(const Location& location);
    void connect();

    FolderMonitorHost& m_host;
    GioPtr<GFileMonitor> m_monitor;
    std::optional<CancelToken> m_pending;
  };
} // namespace luciole
