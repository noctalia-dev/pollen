#include "fs/session/folder_changes.h"

#include "fs/gio_interop.h"
#include "fs/session/folder_patch.h"

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>

namespace {
  // Delay between a change notification and its rescan; slow scans extend it up to the maximum.
  constexpr std::chrono::milliseconds kDelay{80};
  constexpr std::chrono::milliseconds kMaxDelay{2000};
  // Collects writes to existing files in large folders before patching their rows.
  constexpr std::chrono::milliseconds kWriteDelay{400};
  constexpr std::size_t kLargeFolder = 512;
} // namespace

void luciole::FolderChanges::schedule() {
  if (m_frozen) {
    m_dirty = true;
    return;
  }
  if (m_timer != 0) {
    return;
  }
  // A folder that changes continuously is rescanned at most every other scan duration, so scanning cannot
  // consume the whole main thread. For active writes in large directories, coalesce into a single leading-edge
  // window before patching modified children in place, without restarting the timer on further writes.
  auto delay = std::clamp(2 * m_scanDuration, kDelay, kMaxDelay);
  if (m_writing) {
    delay = std::max(delay, kWriteDelay);
  }
  m_timer = g_timeout_add(
      static_cast<guint>(delay.count()),
      [](gpointer data) -> gboolean {
        auto& self = *static_cast<FolderChanges*>(data);
        self.m_timer = 0;
        if (!self.m_dirty && !self.m_written.empty()) {
          self.m_host.writtenDue();
        } else {
          self.m_host.rescanDue();
        }
        return G_SOURCE_REMOVE;
      },
      this
  );
}

bool luciole::FolderChanges::stopTimer() {
  if (m_timer == 0) {
    return false;
  }
  g_source_remove(std::exchange(m_timer, 0));
  return true;
}

std::vector<std::string> luciole::FolderChanges::takeWritten() {
  std::vector<std::string> names(m_written.begin(), m_written.end());
  m_written.clear();
  m_writing = false;
  return names;
}

void luciole::FolderChanges::clear() {
  stopTimer();
  m_dirty = false;
  m_written.clear();
  m_writing = false;
}

void luciole::FolderChanges::setFrozen(bool frozen) {
  m_frozen = frozen;
  if (frozen && stopTimer()) {
    m_dirty = true;
  }
}

void luciole::FolderChanges::defer(bool invalidateFacts) {
  m_deferred.refresh = true;
  m_deferred.invalidateFacts = m_deferred.invalidateFacts || invalidateFacts;
}

luciole::FolderChanges::Deferred luciole::FolderChanges::takeDeferred() { return std::exchange(m_deferred, {}); }

// For large directories, non-structural single-child content changes (e.g. active recordings) patch only the changed
// children in place after a bounded coalesce window instead of rescanning the entire directory on every write chunk.
bool luciole::FolderChanges::patchable(const char* name) const {
  const auto& snapshot = m_listing.listing();
  if (snapshot.status != DirectoryStatus::Ready
      || snapshot.entries.size() <= kLargeFolder
      || m_dirty
      || m_frozen
      // A running scan may have read the child already.
      || !m_host.scanned()
      || snapshot.location->isRecent()
      || snapshot.location->isAdmin()
      || snapshot.location->isNetworkDiscovery()) {
    return false;
  }
  const auto row = m_listing.findRow(name);
  return row
      && !snapshot.entries.brief(*row).symlink
      && (m_written.size() < FolderPatch::kMaxChildren || m_written.contains(name));
}

void luciole::FolderChanges::monitorChanged(GFile* file, GFile* other, GFileMonitorEvent event) {
  // IDs are keyed by child name; events about the folder itself or other locations name no child.
  const auto folder = gioFile(*m_listing.listing().location);
  const auto childName = [&](GFile* child) {
    return GString(g_file_has_parent(child, folder.get()) != FALSE ? g_file_get_basename(child) : nullptr);
  };
  const auto name = childName(file);
  const bool written = event == G_FILE_MONITOR_EVENT_CHANGED || event == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT;
  if (written && name && std::string_view(name.get()) != ".hidden" && patchable(name.get())) {
    m_written.emplace(name.get());
    m_writing = m_writing || event == G_FILE_MONITOR_EVENT_CHANGED;
    schedule();
    return;
  }
  if (!m_written.empty()) {
    // The rescan covers the waiting writes and must not sit out their longer delay.
    m_written.clear();
    m_writing = false;
    stopTimer();
  }
  // Same-directory renames keep the source's ID.
  if (event == G_FILE_MONITOR_EVENT_RENAMED && other != nullptr) {
    m_ids.renamed(name.get(), childName(other).get());
  } else if (name) {
    const bool added = event == G_FILE_MONITOR_EVENT_CREATED || event == G_FILE_MONITOR_EVENT_MOVED_IN;
    if (added || event == G_FILE_MONITOR_EVENT_DELETED || event == G_FILE_MONITOR_EVENT_MOVED_OUT) {
      m_ids.replaced(name.get(), added);
    }
  }
  m_dirty = true;
  if (m_frozen) {
    defer(false);
  } else if (!m_host.scanning()) {
    schedule();
    if (event == G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED) {
      m_host.accessChanged(name != nullptr);
    }
  }
}

void luciole::FolderChanges::monitorStarted(std::optional<FileError> error) {
  if (!error) {
    // Cover changes between the initial enumeration and monitor attachment.
    m_dirty = true;
    if (!m_host.scanning()) {
      schedule();
    }
  }
  m_host.monitorAttached(std::move(error));
}
