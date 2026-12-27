#pragma once

#include "fs/directory_session.h"
#include "fs/file_error.h"
#include "fs/location.h"
#include "fs/location_mount.h"

#include <expected>
#include <functional>
#include <memory>
#include <string>

namespace luciole {
  class DriveMonitor;

  class FolderMountHost {
  public:
    // Each may cancel or destroy the FolderMount.
    // A password prompt or question appeared or went away.
    virtual void mountPromptChanged() = 0;
    // The folder has to wait for its mount.
    virtual void mountStarted() = 0;
    // Not called for a cancelled FolderMount; the error is Cancelled when the user dismissed the prompt.
    virtual void mountFinished(std::expected<Location, FileError> result) = 0;

  protected:
    ~FolderMountHost() = default;
  };

  // Mounts what a view opens: a folder on an unmounted share, or a device. One request runs at a time. Main thread
  // only.
  class FolderMount {
  public:
    explicit FolderMount(FolderMountHost& host) : m_host(host) {}

    // Mounts the folder of a listing that failed because it is not mounted. Does so once until cancel(); other errors,
    // unsupported protocols included, never retry authentication. Returns whether a mount started.
    bool mountUnlisted(const DirectorySnapshot& listing);
    // `mountable` for an entry that stands for a mount, like a server's share.
    void start(const Location& location, bool mountable = false);
    // Unlocks and mounts a drive. `done` gets the folder to open, unless cancelled.
    void openDrive(
        DriveMonitor& drives, const std::string& key, std::function<void(std::expected<Location, FileError>)> done
    );
    // Also lets an unmounted folder be mounted again.
    void cancel();
    // Null until something was mounted.
    MountInteraction* interaction() const { return m_mount ? &m_mount->interaction() : nullptr; }

  private:
    using Done = std::function<void(std::expected<Location, FileError>)>;

    LocationMount& request();
    // Drops the result once cancelled or destroyed.
    Done whileCurrent(Done done) const;

    FolderMountHost& m_host;
    std::unique_ptr<LocationMount> m_mount;
    bool m_attempted = false;
    std::shared_ptr<int> m_current = std::make_shared<int>(0);
  };
} // namespace luciole
