#pragma once

#include "fs/directory_entries.h"
#include "fs/native_listing.h"

#include <cstddef>
#include <cstdint>
#include <gio/gio.h>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>

namespace luciole {
  // Order-independent 128-bit streaming multiset digest plus exact count of directory child names (24 bytes total).
  struct NameFingerprint {
    std::size_t count = 0;
    std::uint64_t xorHash = 0;
    std::uint64_t sumHash = 0;

    bool operator==(const NameFingerprint&) const = default;

    void add(std::string_view name) noexcept {
      std::uint64_t hash = 14695981039346656037ULL;
      for (const char ch : name) {
        hash ^= static_cast<unsigned char>(ch);
        hash *= 1099511628211ULL;
      }
      const auto mix = [](std::uint64_t value) noexcept {
        value += 0x9e3779b97f4a7c15ULL;
        value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
        value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
        return value ^ (value >> 31U);
      };
      ++count;
      xorHash ^= mix(hash);
      sumHash += mix(hash ^ 0x517cc1b727220a95ULL);
    }
  };

  NameFingerprint computeNamesFingerprint(const DirectoryEntries& entries);

  // One child as a probe saw it, without following links.
  struct ChildObservation {
    std::string name;
    bool exists = false;
    bool fromStatx = false;
    FileType type = FileType::Unknown;
    bool symlink = false;
    std::optional<std::uint64_t> size;
    std::optional<std::uint64_t> modifiedSeconds;
    std::optional<ChangeRevision> contentRevision;
    std::optional<std::uint32_t> mode;
    std::optional<std::uint64_t> inode;
    std::optional<std::string> etag;
    std::optional<FileIdentity> identity;
  };

  ChildObservation observeStatxChild(std::string name, const struct statx& st);
  ChildObservation observeInfoChild(std::string name, GFileInfo* info);
  // `structural` is set when the change needs a rescan rather than a row patch.
  bool childObservationChanged(const DirectoryEntry& entry, const ChildObservation& obs, bool& structural);

  DirectoryStamp readInfoStamp(GFileInfo* info, bool native);
  // The stamp ProbePolicy::forceStaticStamp reports for every folder.
  DirectoryStamp staticDirectoryStamp();
} // namespace luciole
