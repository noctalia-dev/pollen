#include "fs/session/folder_patch.h"

#include "fs/background_job.h"
#include "fs/gio_interop.h"
#include "fs/session/entry_reader.h"

#include <gio/gio.h>
#include <utility>

namespace {
  using luciole::FolderPatch;

  FolderPatch::Result readChildren(const FolderPatch::Request& request, const luciole::CancelToken& cancel) {
    const bool unmounted = request.automountMountedCheck ? !request.automountMountedCheck()
                                                         : request.automountConfig
            && luciole::mountState(*request.automountConfig, luciole::readMountedFilesystems())
                != luciole::SystemMountState::Mounted;
    if (unmounted) {
      return std::unexpected(FolderPatch::Failure::Unmounted);
    }
    const bool local = !request.localPath.empty();
    const auto attributes = luciole::listingAttributes(*request.folder, local, request.network);
    luciole::FileIconPool icons;
    icons.setLocalFolder(local ? request.localPath.c_str() : nullptr);
    std::vector<luciole::DirectoryEntry> entries;
    entries.reserve(request.names.size());
    for (const auto& name : request.names) {
      const auto child = luciole::gioFile(request.folder->child(name));
      const luciole::GioPtr<GFileInfo> info(g_file_query_info(
          child.get(), attributes.c_str(), G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, luciole::gioCancellable(cancel), nullptr
      ));
      if (!info) {
        return std::unexpected(FolderPatch::Failure::Unreadable);
      }
      entries.push_back(luciole::readEntry(info.get(), request.folder, icons, local));
    }
    return entries;
  }
} // namespace

void luciole::FolderPatch::start(Request request, std::move_only_function<void(Result)> done) {
  cancel();
  const auto token = m_cancel.emplace();
  runJob<Result>(
      token, [request = std::move(request), token] { return readChildren(request, token); },
      [this, token, done = std::move(done)](JobResult<Result> result) mutable {
        // The destructor cancels, so `this` is alive when the token is not cancelled.
        if (token.cancelled()) {
          return;
        }
        m_cancel.reset();
        done(result ? std::move(*result) : std::unexpected(Failure::Unreadable));
      }
  );
}

void luciole::FolderPatch::cancel() {
  if (m_cancel) {
    m_cancel->cancel();
    m_cancel.reset();
  }
}
