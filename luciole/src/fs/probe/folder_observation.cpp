#include "fs/probe/folder_observation.h"

#include "fs/gio_interop.h"

#include <utility>

namespace {
  luciole::FileType statxFileType(std::uint16_t mode) {
    if (S_ISREG(mode)) {
      return luciole::FileType::Regular;
    }
    if (S_ISDIR(mode)) {
      return luciole::FileType::Directory;
    }
    if (S_ISLNK(mode)) {
      return luciole::FileType::Symlink;
    }
    if (S_ISCHR(mode) || S_ISBLK(mode) || S_ISFIFO(mode) || S_ISSOCK(mode)) {
      return luciole::FileType::Special;
    }
    return luciole::FileType::Unknown;
  }

  std::optional<luciole::ChangeRevision> readModifiedRevision(GFileInfo* info) {
    const auto seconds = luciole::infoUint64(info, G_FILE_ATTRIBUTE_TIME_MODIFIED);
    if (!seconds) {
      return std::nullopt;
    }
    auto nanos = luciole::infoUint32(info, "time::modified-nsec");
    if (!nanos) {
      nanos = luciole::infoUint32(info, G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC).value_or(0) * 1000U;
    }
    return luciole::ChangeRevision{.seconds = *seconds, .nanoseconds = *nanos};
  }
} // namespace

luciole::NameFingerprint luciole::computeNamesFingerprint(const DirectoryEntries& entries) {
  NameFingerprint result;
  for (std::size_t i = 0; i < entries.size(); ++i) {
    result.add(entries.brief(i).name);
  }
  return result;
}

luciole::ChildObservation luciole::observeStatxChild(std::string name, const struct statx& st) {
  ChildObservation obs;
  obs.name = std::move(name);
  obs.exists = true;
  obs.fromStatx = true;
  obs.type = statxFileType(st.stx_mode);
  obs.symlink = S_ISLNK(st.stx_mode);
  if ((st.stx_mask & STATX_INO) != 0) {
    obs.inode = st.stx_ino;
  }
  if ((st.stx_mask & STATX_SIZE) != 0 && st.stx_size <= G_MAXINT64) {
    obs.size = static_cast<std::uint64_t>(st.stx_size);
  }
  if ((st.stx_mask & STATX_MTIME) != 0) {
    obs.modifiedSeconds = static_cast<std::uint64_t>(st.stx_mtime.tv_sec);
  }
  if ((st.stx_mask & STATX_CTIME) != 0) {
    obs.contentRevision =
        ChangeRevision{.seconds = static_cast<std::uint64_t>(st.stx_ctime.tv_sec), .nanoseconds = st.stx_ctime.tv_nsec};
  }
  if ((st.stx_mask & STATX_MODE) != 0) {
    obs.mode = st.stx_mode & 07777U;
  }
  return obs;
}

luciole::ChildObservation luciole::observeInfoChild(std::string name, GFileInfo* info) {
  ChildObservation obs;
  obs.name = std::move(name);
  obs.exists = true;
  obs.type = fileType(g_file_info_get_file_type(info));
  obs.symlink = readIsSymlink(info) != FALSE;
  if (const auto size = infoUint64(info, G_FILE_ATTRIBUTE_STANDARD_SIZE); size && *size <= G_MAXINT64) {
    obs.size = size;
  }
  obs.modifiedSeconds = infoUint64(info, G_FILE_ATTRIBUTE_TIME_MODIFIED);
  obs.contentRevision = readChangeRevision(info);
  if (const auto mode = infoUint32(info, G_FILE_ATTRIBUTE_UNIX_MODE)) {
    obs.mode = *mode & 07777U;
  }
  if (const char* etag = infoString(info, G_FILE_ATTRIBUTE_ETAG_VALUE); etag && *etag) {
    obs.etag = etag;
  }
  obs.identity = readFileIdentity(info);
  return obs;
}

bool luciole::childObservationChanged(const DirectoryEntry& entry, const ChildObservation& obs, bool& structural) {
  if (!obs.exists || obs.type != entry.type || obs.symlink != entry.symlink) {
    structural = true;
    return true;
  }
  if (obs.inode && entry.tags.identity && *obs.inode != entry.tags.inode) {
    structural = true;
    return true;
  }
  if (obs.identity && entry.identity() && *obs.identity != *entry.identity()) {
    structural = true;
    return true;
  }
  if (obs.size && entry.size && *obs.size != *entry.size) {
    return true;
  }
  if (obs.modifiedSeconds && entry.modifiedSeconds && *obs.modifiedSeconds != *entry.modifiedSeconds) {
    return true;
  }
  if (obs.contentRevision && entry.contentRevision) {
    const auto& a = *obs.contentRevision;
    const auto& b = *entry.contentRevision;
    // GIO falls back to microsecond ctime on some backends; compare microseconds when one side is µs-aligned.
    const bool same = a.seconds == b.seconds
        && (a.nanoseconds == b.nanoseconds
            || (obs.fromStatx && b.nanoseconds % 1000U == 0 && (a.nanoseconds / 1000U) == (b.nanoseconds / 1000U))
            || (!obs.fromStatx && a.nanoseconds % 1000U == 0 && (a.nanoseconds / 1000U) == (b.nanoseconds / 1000U)));
    if (!same) {
      return true;
    }
  }
  if (obs.mode && entry.details.mode && *obs.mode != *entry.details.mode) {
    return true;
  }
  if (obs.etag && entry.etag() && *obs.etag != *entry.etag()) {
    return true;
  }
  return false;
}

luciole::DirectoryStamp luciole::readInfoStamp(GFileInfo* info, bool native) {
  DirectoryStamp stamp;
  stamp.modified = readModifiedRevision(info);
  stamp.changed = readChangeRevision(info);
  if (native) {
    stamp.inode = infoUint64(info, G_FILE_ATTRIBUTE_UNIX_INODE);
    if (const auto links = infoUint32(info, G_FILE_ATTRIBUTE_UNIX_NLINK)) {
      stamp.nlink = *links;
    }
  } else if (const char* etag = infoString(info, G_FILE_ATTRIBUTE_ETAG_VALUE); etag && *etag) {
    stamp.etag = etag;
  }
  return stamp;
}

luciole::DirectoryStamp luciole::staticDirectoryStamp() {
  DirectoryStamp stamp;
  stamp.etag = "static";
  return stamp;
}
