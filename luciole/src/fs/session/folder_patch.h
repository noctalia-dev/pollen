#pragma once

#include "fs/cancel_token.h"
#include "fs/directory_entries.h"
#include "fs/session/listing_host.h"
#include "fs/system_mounts.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace luciole {
  // The published listing whose rows are patched.
  class FolderPatchHost {
  public:
    struct Folder {
      std::shared_ptr<const Location> location;
      std::string localPath; // Empty when the folder is not local.
      bool network = false;
      bool automount = false;
      // The folder's automount, which reading must not mount.
      std::optional<MountConfiguration> automountConfig;
      std::function<bool()> automountMountedCheck; // Overrides the check of automountConfig.
    };
    virtual Folder patchedFolder() const = 0;
    // Gives a row that was read again its ID. False when it is another file than `previous`.
    virtual bool identifyPatched(DirectoryEntry& entry, const DirectoryEntry& previous) const = 0;
    // Fills in what is already known about a freshly read row.
    virtual void completeRow(DirectoryEntry& entry) const = 0;

    // How a patch ends; each may destroy it. The rows were read; empty when they did not change.
    virtual void patched(std::optional<DirectoryEntries> entries) = 0;
    virtual void patchUnmounted() = 0;
    // The change is more than a patch can show.
    virtual void rescan(bool invalidateFacts) = 0;

  protected:
    ~FolderPatchHost() = default;
  };

  // Updates a few rows of an ordinary published listing in place. Any structural change (create, delete,
  // replacement, a link, or a folder whose icon may have changed) needs a rescan instead. Main thread only.
  class FolderPatch {
  public:
    static constexpr std::size_t kMaxChildren = 32;

    FolderPatch(ListingHost& listing, FolderPatchHost& host) : m_listing(listing), m_host(host) {}
    ~FolderPatch() { cancel(); }
    FolderPatch(const FolderPatch&) = delete;
    FolderPatch& operator=(const FolderPatch&) = delete;

    bool running() const { return m_cancel.has_value(); }
    // Only while not running. `invalidateFacts` when a file's facts may have changed without its stamp.
    void start(std::vector<std::string> names, bool invalidateFacts);
    // A cancelled patch does not reach the host.
    void cancel();

  private:
    enum class Failure : std::uint8_t { Unmounted, Unreadable };
    using Result = std::expected<std::vector<DirectoryEntry>, Failure>;

    static Result
    read(const FolderPatchHost::Folder& folder, const std::vector<std::string>& names, const CancelToken& cancel);
    void finished(Result result, bool invalidateFacts);
    void apply(std::vector<DirectoryEntry> rows, bool invalidateFacts);

    ListingHost& m_listing;
    FolderPatchHost& m_host;
    std::optional<CancelToken> m_cancel;
  };
} // namespace luciole
