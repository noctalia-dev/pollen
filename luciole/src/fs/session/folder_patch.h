#pragma once

#include "fs/cancel_token.h"
#include "fs/directory_entries.h"
#include "fs/system_mounts.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace luciole {
  // Reads a few children of a published folder again on a worker, one patch at a time. Main thread only.
  class FolderPatch {
  public:
    struct Request {
      std::shared_ptr<const Location> folder;
      std::string localPath; // Empty when the folder is not local.
      std::vector<std::string> names;
      bool network = false;
      // Set for an automount, which reading must not mount.
      std::optional<MountConfiguration> automountConfig;
      std::function<bool()> automountMountedCheck; // Overrides the check of automountConfig.
    };
    enum class Failure : std::uint8_t { Unmounted, Unreadable };
    using Result = std::expected<std::vector<DirectoryEntry>, Failure>;

    FolderPatch() = default;
    ~FolderPatch() { cancel(); }
    FolderPatch(const FolderPatch&) = delete;
    FolderPatch& operator=(const FolderPatch&) = delete;

    bool running() const { return m_cancel.has_value(); }
    // done may destroy the patch. A cancelled patch never calls it.
    void start(Request request, std::move_only_function<void(Result)> done);
    void cancel();

  private:
    std::optional<CancelToken> m_cancel;
  };
} // namespace luciole
