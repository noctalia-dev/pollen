#pragma once

#include "fs/cancel_token.h"
#include "fs/file_error.h"
#include "fs/file_metadata.h"
#include "fs/location.h"
#include "fs/native_listing.h"

#include <gio/gio.h>
#include <memory>
#include <optional>
#include <utility>

namespace luciole {
  class FolderMetadataHost {
  public:
    virtual void folderStamped(DirectoryStamp stamp) = 0;
    // More facts or an error arrived. May cancel the queries.
    virtual void folderMetadataRead() = 0;

  protected:
    ~FolderMetadataHost() = default;
  };

  // The open folder's own access rights and filesystem, queried once per scan. The host cancels the token before it
  // goes away. Main thread only.
  class FolderMetadata : public std::enable_shared_from_this<FolderMetadata> {
  public:
    FolderMetadata(FolderMetadataHost& host, std::shared_ptr<const Location> folder, bool local, CancelToken cancel)
        : m_host(host), m_folder(std::move(folder)), m_local(local), m_cancel(std::move(cancel)) {}

    void query();
    // Reads the filesystem again, for its free space.
    void refreshFilesystem();
    // Ignores answers that are still due.
    void abandon();
    // True until both answers arrived, also before query().
    bool pending() const { return m_accessPending || m_filesystemPending; }

    const DirectoryMetadata& facts() const { return m_facts; }
    const std::optional<FileError>& accessError() const { return m_accessError; }
    const std::optional<FileError>& filesystemError() const { return m_filesystemError; }

  private:
    void queryFilesystem();
    void accessRead(GFileInfo* info, const GError* error);
    void filesystemRead(GFileInfo* info, const GError* error);

    FolderMetadataHost& m_host;
    std::shared_ptr<const Location> m_folder;
    bool m_local;
    CancelToken m_cancel;
    DirectoryMetadata m_facts;
    std::optional<FileError> m_accessError;
    std::optional<FileError> m_filesystemError;
    bool m_accessPending = true;
    bool m_filesystemPending = true;
  };
} // namespace luciole
