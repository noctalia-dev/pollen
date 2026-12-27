#pragma once

#include "fs/session/entry_ids.h"
#include "fs/session/folder_monitor.h"
#include "fs/session/listing_host.h"

#include <chrono>
#include <glib.h>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace luciole {
  class FolderChangesHost {
  public:
    // A scan runs. It looks at waiting changes when it ends.
    virtual bool scanning() const = 0;
    // The last scan ended and its listing counts; a discarded one still owes a full rescan.
    virtual bool scanned() const = 0;

    // Each of these may destroy the FolderChanges.
    virtual void rescanDue() = 0;
    // Files were written; takeWritten() names them.
    virtual void writtenDue() = 0;
    // The rights of the folder, or of one of its children, changed.
    virtual void accessChanged(bool child) = 0;
    virtual void monitorAttached(std::optional<FileError> error) = 0;

  protected:
    ~FolderChangesHost() = default;
  };

  // Changes in the open folder that its listing does not show yet: watches for them, collects them, and says when to
  // read the folder again. While the rows are frozen, they wait. Main thread only.
  class FolderChanges final : FolderMonitorHost {
  public:
    FolderChanges(ListingHost& listing, FolderChangesHost& host, EntryIds& ids)
        : m_listing(listing), m_host(host), m_ids(ids) {}
    ~FolderChanges() { stopTimer(); }
    FolderChanges(const FolderChanges&) = delete;
    FolderChanges& operator=(const FolderChanges&) = delete;

    // Returns why the folder cannot be monitored.
    std::optional<FileError> startMonitor(const Location& location) { return m_monitor.start(location); }
    void stopMonitor() { m_monitor.stop(); }
    bool monitorActive() const { return m_monitor.active(); }
    bool monitorPending() const { return m_monitor.pending(); }

    // The listing is out of date and needs a rescan.
    bool dirty() const { return m_dirty; }
    void markDirty() { m_dirty = true; }
    bool waiting() const { return m_dirty || !m_written.empty(); }
    // Reads the waiting changes after a delay that suits a folder whose last scan took this long.
    void schedule();
    void setScanDuration(std::chrono::milliseconds duration) { m_scanDuration = duration; }
    std::vector<std::string> takeWritten();
    // A scan starts or the folder closes: it covers what waits.
    void clear();

    // Rows must not change under an active drag or an open menu.
    bool frozen() const { return m_frozen; }
    void setFrozen(bool frozen);
    // A refresh to do once the rows may change again.
    struct Deferred {
      bool refresh = false;
      bool invalidateFacts = false;
    };
    void defer(bool invalidateFacts);
    Deferred takeDeferred();

  private:
    void monitorChanged(GFile* file, GFile* other, GFileMonitorEvent event) override;
    void monitorStarted(std::optional<FileError> error) override;
    bool patchable(const char* name) const;
    bool stopTimer();

    ListingHost& m_listing;
    FolderChangesHost& m_host;
    EntryIds& m_ids;
    FolderMonitor m_monitor{*this};
    guint m_timer = 0;
    bool m_dirty = false;
    // Files to patch; a full rescan requested by m_dirty covers them.
    std::unordered_set<std::string> m_written;
    // One of them is still being written.
    bool m_writing = false;
    bool m_frozen = false;
    Deferred m_deferred;
    std::chrono::milliseconds m_scanDuration{0};
  };
} // namespace luciole
