#include "fs/probe/probe_job.h"

#include "fs/gio_interop.h"
#include "fs/gio_ptr.h"

#include <algorithm>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <string_view>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace {
  constexpr const char* kProviderStampAttributes = G_FILE_ATTRIBUTE_TIME_MODIFIED
      ",time::modified-nsec," G_FILE_ATTRIBUTE_TIME_MODIFIED_USEC "," G_FILE_ATTRIBUTE_TIME_CHANGED
      ",time::changed-nsec," G_FILE_ATTRIBUTE_TIME_CHANGED_USEC "," G_FILE_ATTRIBUTE_ETAG_VALUE;
  constexpr const char* kProviderChildStampAttributes = G_FILE_ATTRIBUTE_STANDARD_TYPE
      "," G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK "," G_FILE_ATTRIBUTE_STANDARD_SIZE "," G_FILE_ATTRIBUTE_TIME_MODIFIED
      "," G_FILE_ATTRIBUTE_TIME_CHANGED ",time::changed-nsec," G_FILE_ATTRIBUTE_TIME_CHANGED_USEC
      "," G_FILE_ATTRIBUTE_UNIX_MODE "," G_FILE_ATTRIBUTE_ETAG_VALUE "," G_FILE_ATTRIBUTE_ID_FILE
      "," G_FILE_ATTRIBUTE_ID_FILESYSTEM;
  constexpr const char* kProviderEnumStampAttributes = G_FILE_ATTRIBUTE_STANDARD_NAME
      "," G_FILE_ATTRIBUTE_STANDARD_TYPE "," G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK "," G_FILE_ATTRIBUTE_STANDARD_SIZE
      "," G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_CHANGED
      ",time::changed-nsec," G_FILE_ATTRIBUTE_TIME_CHANGED_USEC "," G_FILE_ATTRIBUTE_UNIX_MODE
      "," G_FILE_ATTRIBUTE_ETAG_VALUE "," G_FILE_ATTRIBUTE_ID_FILE "," G_FILE_ATTRIBUTE_ID_FILESYSTEM;
  constexpr std::size_t kMaxFallbackEnumEntries = 200'000;

  bool shouldProbeChildren(const luciole::ProbeJob& job) {
    if (job.childNames.empty()) {
      return false;
    }
    if (job.anyUnstamped || !job.stamp || !job.stamp->usable()) {
      return true;
    }
    return std::ranges::any_of(job.knownStamps, [&](const auto& known) { return known == *job.stamp; });
  }

  void enumerateNativeNames(int dirfd, luciole::ProbeJob& job, GCancellable* cancellable) {
    const int dupFd = ::fcntl(dirfd, F_DUPFD_CLOEXEC, 0);
    if (dupFd < 0) {
      return;
    }
    DIR* dir = ::fdopendir(dupFd);
    if (dir == nullptr) {
      ::close(dupFd);
      return;
    }
    job.enumerated = true;
    job.enumerationComplete = true;
    for (;;) {
      if (g_cancellable_is_cancelled(cancellable) != FALSE) {
        job.cancelled = true;
        job.enumerationComplete = false;
        break;
      }
      errno = 0;
      const dirent* entry = ::readdir(dir);
      if (entry == nullptr) {
        if (errno != 0) {
          job.enumerationComplete = false;
        }
        break;
      }
      const std::string_view name(entry->d_name);
      if (name.empty() || name == "." || name == "..") {
        continue;
      }
      if (job.nameFingerprint.count >= kMaxFallbackEnumEntries) {
        job.enumerationComplete = false;
        break;
      }
      job.nameFingerprint.add(name);
    }
    ::closedir(dir);
  }

  void probeNative(luciole::ProbeJob& job, GCancellable* cancellable) {
    const auto isMounted = [&] {
      if (job.automountMountedCheck) {
        return job.automountMountedCheck();
      }
      return !job.mountConfig
          || luciole::mountState(*job.mountConfig, luciole::readMountedFilesystems())
          == luciole::SystemMountState::Mounted;
    };
    if (job.hasAutomount && !isMounted()) {
      job.status = luciole::ProbeStatus::Unmounted;
      return;
    }
    struct statx info{};
    if (::statx(
            AT_FDCWD, job.nativePath->c_str(), AT_STATX_FORCE_SYNC | AT_NO_AUTOMOUNT,
            STATX_INO | STATX_NLINK | STATX_MTIME | STATX_CTIME, &info
        )
        != 0) {
      job.status = luciole::ProbeStatus::Failed;
      return;
    }
    const auto realDev = static_cast<std::uint64_t>(makedev(info.stx_dev_major, info.stx_dev_minor));
    const auto dev = job.deviceOverride ? job.deviceOverride().value_or(realDev) : realDev;
    job.observedDevice = dev;
    const bool deviceChanged =
        job.hasAutomount && !job.expectedDevices.empty() && !std::ranges::contains(job.expectedDevices, dev);
    if (job.hasAutomount) {
#ifdef STATX_ATTR_AUTOMOUNT
      if ((info.stx_attributes_mask & STATX_ATTR_AUTOMOUNT) != 0 && (info.stx_attributes & STATX_ATTR_AUTOMOUNT) != 0) {
        job.status = luciole::ProbeStatus::Unmounted;
        return;
      }
#endif
      // Distinguish a concurrent unmount race from a remount that acquired a different anonymous st_dev.
      if (deviceChanged && !isMounted()) {
        job.status = luciole::ProbeStatus::Unmounted;
        return;
      }
    }
    job.status = luciole::ProbeStatus::Ok;
    if (job.forceStaticStamp) {
      job.stamp = luciole::staticDirectoryStamp();
    } else if (job.forceUnstamped) {
      job.stamp = luciole::DirectoryStamp{};
    } else {
      job.stamp = luciole::readStatxStamp(info);
    }
    if (deviceChanged) {
      return;
    }
    const bool needFallbackEnum = job.enumerateFallback && (!job.stamp || !job.stamp->usable());
    const bool needChildren = shouldProbeChildren(job);
    if ((!needFallbackEnum && !needChildren) || g_cancellable_is_cancelled(cancellable) != FALSE) {
      return;
    }
    const int dirfd = ::open(job.nativePath->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd < 0) {
      return;
    }
    struct stat dirStat{};
    if (::fstat(dirfd, &dirStat) == 0
        && static_cast<std::uint64_t>(dirStat.st_dev) == realDev
        && dirStat.st_ino == info.stx_ino) {
      if (needFallbackEnum) {
        enumerateNativeNames(dirfd, job, cancellable);
      }
      if (!job.cancelled && needChildren) {
        job.probedChildren = true;
        job.observations.reserve(job.childNames.size());
        for (const auto& name : job.childNames) {
          if (g_cancellable_is_cancelled(cancellable) != FALSE) {
            job.cancelled = true;
            break;
          }
          struct statx childSt{};
          if (::statx(
                  dirfd, name.c_str(), AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT | AT_STATX_FORCE_SYNC,
                  STATX_INO | STATX_TYPE | STATX_MODE | STATX_SIZE | STATX_MTIME | STATX_CTIME, &childSt
              )
              == 0) {
            job.observations.push_back(luciole::observeStatxChild(name, childSt));
          } else if (errno == ENOENT) {
            luciole::ChildObservation missing;
            missing.name = name;
            missing.fromStatx = true;
            job.observations.push_back(std::move(missing));
          }
        }
      }
    }
    ::close(dirfd);
  }

  void probeGvfsFallbackEnum(GFile* folder, luciole::ProbeJob& job, GCancellable* cancellable) {
    GError* error = nullptr;
    const luciole::GioPtr<GFileEnumerator> enumerator(g_file_enumerate_children(
        folder, kProviderEnumStampAttributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, &error
    ));
    if (!enumerator) {
      job.cancelled = error != nullptr && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
      g_clear_error(&error);
      job.status = luciole::ProbeStatus::Failed;
      return;
    }
    job.status = luciole::ProbeStatus::Ok;
    job.enumerated = true;
    job.enumerationComplete = true;
    for (;;) {
      GError* iterError = nullptr;
      const luciole::GioPtr<GFileInfo> childInfo(
          g_file_enumerator_next_file(enumerator.get(), cancellable, &iterError)
      );
      if (!childInfo) {
        if (iterError != nullptr) {
          job.cancelled = g_error_matches(iterError, G_IO_ERROR, G_IO_ERROR_CANCELLED) != FALSE;
          g_clear_error(&iterError);
          job.enumerationComplete = false;
          job.enumerated = false;
          job.status = luciole::ProbeStatus::Failed;
        }
        break;
      }
      const char* rawName = g_file_info_get_name(childInfo.get());
      if (rawName == nullptr || *rawName == '\0') {
        continue;
      }
      const std::string_view name(rawName);
      if (name == "." || name == "..") {
        continue;
      }
      if (job.nameFingerprint.count >= kMaxFallbackEnumEntries) {
        job.enumerationComplete = false;
        break;
      }
      job.nameFingerprint.add(name);
      if (job.wantedChildren.contains(name)) {
        job.observations.push_back(luciole::observeInfoChild(std::string(name), childInfo.get()));
      }
    }
    g_file_enumerator_close(enumerator.get(), nullptr, nullptr);
    if (job.status == luciole::ProbeStatus::Ok && !job.cancelled && !job.stamp.has_value()) {
      job.stamp = luciole::DirectoryStamp{};
    }
  }

  void probeGvfs(luciole::ProbeJob& job, GCancellable* cancellable) {
    const auto folder = luciole::gioFile(job.location);
    if (job.enumerateFallback && job.allKnownUnstamped) {
      probeGvfsFallbackEnum(folder.get(), job, cancellable);
      return;
    }
    if (job.allKnownUnstamped) {
      job.status = luciole::ProbeStatus::Ok;
      job.stamp = luciole::DirectoryStamp{};
    } else {
      GError* error = nullptr;
      const luciole::GioPtr<GFileInfo> info(g_file_query_info(
          folder.get(), kProviderStampAttributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, &error
      ));
      if (!info) {
        job.cancelled = error != nullptr && g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
        g_clear_error(&error);
        job.status = luciole::ProbeStatus::Failed;
        return;
      }
      job.status = luciole::ProbeStatus::Ok;
      if (job.forceStaticStamp) {
        job.stamp = luciole::staticDirectoryStamp();
      } else if (job.forceUnstamped) {
        job.stamp = luciole::DirectoryStamp{};
      } else {
        job.stamp = luciole::readInfoStamp(info.get(), false);
      }
      const bool stampChangedForAll = job.stamp
          && job.stamp->usable()
          && !job.anyUnstamped
          && std::ranges::none_of(job.knownStamps, [&](const auto& known) { return known == *job.stamp; });
      if (job.enumerateFallback && !stampChangedForAll) {
        probeGvfsFallbackEnum(folder.get(), job, cancellable);
        return;
      }
    }
    if (!shouldProbeChildren(job) || g_cancellable_is_cancelled(cancellable) != FALSE) {
      return;
    }
    job.probedChildren = true;
    job.observations.reserve(job.childNames.size());
    for (const auto& name : job.childNames) {
      if (g_cancellable_is_cancelled(cancellable) != FALSE) {
        job.cancelled = true;
        break;
      }
      const auto child = luciole::gioFile(job.location.child(name));
      GError* childError = nullptr;
      const luciole::GioPtr<GFileInfo> childInfo(g_file_query_info(
          child.get(), kProviderChildStampAttributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, cancellable, &childError
      ));
      if (childInfo) {
        job.observations.push_back(luciole::observeInfoChild(name, childInfo.get()));
      } else {
        const bool cancelled = childError != nullptr && g_error_matches(childError, G_IO_ERROR, G_IO_ERROR_CANCELLED);
        const bool missing = childError != nullptr && g_error_matches(childError, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
        g_clear_error(&childError);
        if (cancelled) {
          job.cancelled = true;
          break;
        }
        if (missing) {
          luciole::ChildObservation missingObs;
          missingObs.name = name;
          job.observations.push_back(std::move(missingObs));
        }
      }
    }
  }
} // namespace

void luciole::runProbe(ProbeJob& job, GCancellable* cancellable) {
  if (g_cancellable_is_cancelled(cancellable) != FALSE) {
    job.cancelled = true;
  } else if (job.nativePath) {
    probeNative(job, cancellable);
  } else {
    probeGvfs(job, cancellable);
  }
}
