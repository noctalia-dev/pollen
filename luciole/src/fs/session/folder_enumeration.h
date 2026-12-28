#pragma once

#include "fs/cancel_token.h"
#include "fs/directory_entries.h"
#include "fs/file_error.h"
#include "fs/gio_interop.h"

#include <cstddef>
#include <gio/gio.h>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace luciole {
  class FolderEnumerationHost {
  public:
    // Both may cancel the enumeration. The entries have no IDs yet.
    virtual void entriesRead(std::vector<DirectoryEntry> entries) = 0;
    virtual void enumerationEnded(std::vector<DirectoryEntry> lastEntries, std::optional<FileError> error) = 0;

  protected:
    ~FolderEnumerationHost() = default;
  };

  // Lists a folder through GIO, in batches. The host cancels the token before it goes away. Main thread only.
  class FolderEnumeration : public std::enable_shared_from_this<FolderEnumeration> {
  public:
    struct Folder {
      std::shared_ptr<const Location> location;
      bool local = false;
      bool network = false;
    };
    // `limit` is the most entries to read; 0 reads all.
    FolderEnumeration(
        FolderEnumerationHost& host, FileIconPool& icons, Folder folder, std::size_t limit, CancelToken cancel
    )
        : m_host(host), m_icons(icons), m_folder(std::move(folder)), m_limit(limit), m_cancel(std::move(cancel)) {}
    ~FolderEnumeration();
    FolderEnumeration(const FolderEnumeration&) = delete;
    FolderEnumeration& operator=(const FolderEnumeration&) = delete;

    void start();

  private:
    void openFailed(FileError error);
    void next();
    void batchRead(const GList* infos);

    FolderEnumerationHost& m_host;
    FileIconPool& m_icons;
    Folder m_folder;
    std::size_t m_limit;
    std::size_t m_read = 0;
    CancelToken m_cancel;
    GioPtr<GFileEnumerator> m_enumerator;
  };
} // namespace luciole
