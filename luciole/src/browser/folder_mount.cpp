#include "browser/folder_mount.h"

#include "fs/drive_monitor.h"

#include <utility>

bool luciole::FolderMount::mountUnlisted(const DirectorySnapshot& listing) {
  if (m_attempted
      || !listing.location
      || listing.location->isNative()
      || listing.status != DirectoryStatus::Error
      || !listing.error
      || listing.error->kind != FileErrorKind::NotMounted) {
    return false;
  }
  start(*listing.location);
  return true;
}

void luciole::FolderMount::start(const Location& location, bool mountable) {
  m_attempted = true;
  request().start(
      location, whileCurrent([&host = m_host](std::expected<Location, FileError> result) {
        host.mountFinished(std::move(result));
      }),
      mountable
  );
  m_host.mountStarted();
}

void luciole::FolderMount::openDrive(DriveMonitor& drives, const std::string& key, Done done) {
  drives.mount(key, request(), whileCurrent(std::move(done)));
}

void luciole::FolderMount::cancel() {
  m_current = std::make_shared<int>(0);
  m_attempted = false;
  if (m_mount) {
    m_mount->cancel();
  }
}

luciole::LocationMount& luciole::FolderMount::request() {
  if (!m_mount) {
    m_mount = std::make_unique<LocationMount>();
    m_mount->setChangedCallback([this] { m_host.mountPromptChanged(); });
  }
  return *m_mount;
}

luciole::FolderMount::Done luciole::FolderMount::whileCurrent(Done done) const {
  return [current = std::weak_ptr(m_current), done = std::move(done)](std::expected<Location, FileError> result) {
    if (!current.expired()) {
      done(std::move(result));
    }
  };
}
