#include "fs/session/folder_patch.h"

#include "fs/background_job.h"
#include "fs/gio_interop.h"
#include "fs/session/entry_compare.h"
#include "fs/session/entry_reader.h"

#include <gio/gio.h>
#include <utility>

void luciole::FolderPatch::start(std::vector<std::string> names, bool invalidateFacts) {
  const auto& entries = m_listing.listing().entries;
  auto folder = m_host.patchedFolder();
  for (const auto& name : names) {
    const auto row = m_listing.findRow(name);
    if (!row
        || entries[*row].symlink
        || (invalidateFacts && !folder.network && entries[*row].type == FileType::Directory)) {
      m_host.rescan(invalidateFacts);
      return;
    }
  }
  const auto token = m_cancel.emplace();
  runJob<Result>(
      token, [folder = std::move(folder), names = std::move(names), token] { return read(folder, names, token); },
      [this, token, invalidateFacts](JobResult<Result> result) {
        // The destructor cancels, so `this` is alive when the token is not cancelled.
        if (token.cancelled()) {
          return;
        }
        m_cancel.reset();
        finished(result ? std::move(*result) : std::unexpected(Failure::Unreadable), invalidateFacts);
      }
  );
}

void luciole::FolderPatch::cancel() {
  if (m_cancel) {
    m_cancel->cancel();
    m_cancel.reset();
  }
}

luciole::FolderPatch::Result luciole::FolderPatch::read(
    const FolderPatchHost::Folder& folder, const std::vector<std::string>& names, const CancelToken& cancel
) {
  const bool unmounted = folder.automountMountedCheck ? !folder.automountMountedCheck()
                                                      : folder.automountConfig
          && mountState(*folder.automountConfig, readMountedFilesystems()) != SystemMountState::Mounted;
  if (unmounted) {
    return std::unexpected(Failure::Unmounted);
  }
  const bool local = !folder.localPath.empty();
  const auto attributes = listingAttributes(*folder.location, local, folder.network || folder.automount);
  FileIconPool icons;
  icons.setLocalFolder(local ? folder.localPath.c_str() : nullptr);
  std::vector<DirectoryEntry> rows;
  rows.reserve(names.size());
  for (const auto& name : names) {
    const auto child = gioFile(folder.location->child(name));
    const GioPtr<GFileInfo> info(g_file_query_info(
        child.get(), attributes.c_str(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, gioCancellable(cancel), nullptr
    ));
    if (!info) {
      return std::unexpected(Failure::Unreadable);
    }
    rows.push_back(readEntry(info.get(), folder.location, icons, local));
  }
  return rows;
}

void luciole::FolderPatch::finished(Result result, bool invalidateFacts) {
  if (!result && result.error() == Failure::Unmounted) {
    m_host.patchUnmounted();
  } else if (m_listing.rowsFrozen()) {
    m_listing.refreshWhenUnfrozen(invalidateFacts);
  } else if (result) {
    apply(std::move(*result), invalidateFacts);
  } else {
    m_host.rescan(invalidateFacts);
  }
}

void luciole::FolderPatch::apply(std::vector<DirectoryEntry> rows, bool invalidateFacts) {
  const auto& shown = m_listing.listing().entries;
  std::vector<DirectoryEntry> entries(shown.begin(), shown.end());
  bool changed = false;
  for (auto& entry : rows) {
    const auto row = m_listing.findRow(entry.name);
    if (!row) {
      m_host.rescan(invalidateFacts);
      return;
    }
    auto& previous = entries[*row];
    if (entry.symlink
        || previous.symlink
        || entry.type != previous.type
        || entry.hidden != previous.hidden
        || entry.displayName() != previous.displayName()
        || !m_host.identifyPatched(entry, previous)) {
      m_host.rescan(invalidateFacts);
      return;
    }
    m_host.completeRow(entry);
    if (!sameEntry(previous, entry) || previous.id != entry.id || !sameIcon(previous.icon, entry.icon)) {
      previous = std::move(entry);
      changed = true;
    }
  }
  m_host.patched(changed ? std::optional(DirectoryEntries(std::move(entries))) : std::nullopt);
}
