#include "fs/session/entry_reader.h"

#include "fs/filename.h"

#include <optional>
#include <stdexcept>
#include <utility>

namespace {
  constexpr const char* kAttributes = G_FILE_ATTRIBUTE_STANDARD_NAME
      "," G_FILE_ATTRIBUTE_STANDARD_DISPLAY_NAME "," G_FILE_ATTRIBUTE_STANDARD_TYPE
      "," G_FILE_ATTRIBUTE_STANDARD_IS_HIDDEN "," G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK
      "," G_FILE_ATTRIBUTE_STANDARD_SIZE "," G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_ACCESS
      "," G_FILE_ATTRIBUTE_TIME_CREATED "," G_FILE_ATTRIBUTE_OWNER_USER "," G_FILE_ATTRIBUTE_OWNER_GROUP
      "," G_FILE_ATTRIBUTE_UNIX_MODE "," G_FILE_ATTRIBUTE_TIME_CHANGED
      ",time::changed-nsec," G_FILE_ATTRIBUTE_TIME_CHANGED_USEC "," G_FILE_ATTRIBUTE_ETAG_VALUE
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_RENAME "," G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_DELETE "," G_FILE_ATTRIBUTE_STANDARD_FAST_CONTENT_TYPE
      "," G_FILE_ATTRIBUTE_ID_FILE "," G_FILE_ATTRIBUTE_ID_FILESYSTEM;
  // Mounted network shares omit per-child access(R/W/X) and content sniffing: on NFS/SMB those send synchronous
  // ACCESS and OPEN/READ RPCs per entry instead of letting READDIRPLUS satisfy enumeration.
  constexpr const char* kProbeAttributes =
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_READ "," G_FILE_ATTRIBUTE_ACCESS_CAN_WRITE "," G_FILE_ATTRIBUTE_ACCESS_CAN_EXECUTE
      "," G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE;
  // Local folders derive icons from the content type instead; see FileIconPool::getLocal.
  constexpr const char* kProviderAttributes =
      "," G_FILE_ATTRIBUTE_STANDARD_ICON "," G_FILE_ATTRIBUTE_STANDARD_TARGET_URI;
  constexpr const char* kTrashAttributes =
      "," G_FILE_ATTRIBUTE_TRASH_ORIG_PATH "," G_FILE_ATTRIBUTE_TRASH_DELETION_DATE;
  // When a Recent item was last used; GVfs's recent backend reports it.
  constexpr const char* kRecentModified = "recent::modified";

  // A Recent item stands for its target file. Its folder is shown as context, and the time it was last used, which
  // Recent sorts by, is its access time.
  void readRecentItem(GFileInfo* info, luciole::DirectoryEntry& entry) {
    if (const auto used = luciole::infoUint64(info, kRecentModified)) {
      entry.details.accessedSeconds = used;
    }
    const char* target = luciole::infoString(info, G_FILE_ATTRIBUTE_STANDARD_TARGET_URI);
    if (target == nullptr) {
      return;
    }
    try {
      auto location = luciole::Location::fromUri(target);
      const auto parent = location.parent();
      const auto path = parent ? parent->nativePath() : std::nullopt;
      entry.setParentDisplayName(path ? luciole::filenameDisplayText(*path) : "");
      entry.setShortcutTarget(std::move(location));
    } catch (const std::invalid_argument&) {
      // A malformed target leaves the item without a file to open; it is never guessed from its name.
    }
  }
} // namespace

std::string luciole::listingAttributes(const Location& folder, bool local, bool network) {
  std::string attributes = kAttributes;
  if (!network) {
    attributes.append(kProbeAttributes);
  }
  if (!local) {
    attributes.append(kProviderAttributes);
  }
  if (folder.isTrash()) {
    attributes.append(kTrashAttributes);
  }
  if (folder.isRecent()) {
    attributes.append(",").append(kRecentModified);
  }
  return attributes;
}

std::string luciole::rowAttributes(std::uint8_t details, bool network) {
  std::string attributes = G_FILE_ATTRIBUTE_STANDARD_NAME
      "," G_FILE_ATTRIBUTE_STANDARD_DISPLAY_NAME "," G_FILE_ATTRIBUTE_STANDARD_TYPE
      "," G_FILE_ATTRIBUTE_STANDARD_IS_HIDDEN "," G_FILE_ATTRIBUTE_STANDARD_IS_SYMLINK
      "," G_FILE_ATTRIBUTE_STANDARD_SIZE "," G_FILE_ATTRIBUTE_TIME_MODIFIED "," G_FILE_ATTRIBUTE_TIME_CHANGED
      ",time::changed-nsec," G_FILE_ATTRIBUTE_TIME_CHANGED_USEC "," G_FILE_ATTRIBUTE_ETAG_VALUE
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_RENAME "," G_FILE_ATTRIBUTE_ACCESS_CAN_TRASH
      "," G_FILE_ATTRIBUTE_ACCESS_CAN_DELETE "," G_FILE_ATTRIBUTE_STANDARD_FAST_CONTENT_TYPE
      "," G_FILE_ATTRIBUTE_ID_FILE "," G_FILE_ATTRIBUTE_ID_FILESYSTEM;
  if (network) {
    // Without access::can-execute, the context menu's Run entry falls back to the mode's execute bits.
    details |= EntryDetails::Permissions;
  } else {
    attributes.append(kProbeAttributes);
  }
  for (const auto& [flag, attribute] :
       {std::pair{EntryDetails::Accessed, G_FILE_ATTRIBUTE_TIME_ACCESS},
        std::pair{EntryDetails::Created, G_FILE_ATTRIBUTE_TIME_CREATED},
        std::pair{EntryDetails::Owner, G_FILE_ATTRIBUTE_OWNER_USER},
        std::pair{EntryDetails::Group, G_FILE_ATTRIBUTE_OWNER_GROUP},
        std::pair{EntryDetails::Permissions, G_FILE_ATTRIBUTE_UNIX_MODE}}) {
    if ((details & flag) != 0) {
      attributes.append(",").append(attribute);
    }
  }
  return attributes;
}

luciole::DirectoryEntry
luciole::readEntry(GFileInfo* info, const std::shared_ptr<const Location>& folder, FileIconPool& icons, bool local) {
  const char* name = g_file_info_get_name(info);
  DirectoryEntry entry{
      .id = 0,
      .place = EntryPlace::inFolder(folder),
      .name = name,
      .type = fileType(g_file_info_get_file_type(info)),
      .hidden = infoBoolean(info, G_FILE_ATTRIBUTE_STANDARD_IS_HIDDEN).value_or(false) || name[0] == '.',
      .symlink = readIsSymlink(info),
      .size = std::nullopt,
      .modifiedSeconds = std::nullopt,
      .access = readFileAccess(info),
  };
  entry.setDisplayName(g_file_info_get_display_name(info));
  if (entry.type == FileType::Shortcut) {
    if (const char* target = infoString(info, G_FILE_ATTRIBUTE_STANDARD_TARGET_URI)) {
      try {
        entry.setShortcutTarget(Location::fromUri(target));
      } catch (const std::invalid_argument&) {
        // A malformed provider target stays non-navigable; it is never guessed from display text.
      }
    }
  }
  entry.contentType = readContentType(info);
  entry.icon = local
      ? icons.getLocal(
            name, g_file_info_get_file_type(info), entry.contentType ? entry.contentType->c_str() : nullptr, *folder
        )
      : icons.get(info, *folder);
  if (folder->isTrash()) {
    auto trash = readTrashInfo(info);
    entry.setParentDisplayName(trashOriginalParentText(trash));
    entry.setTrash(std::move(trash));
  }
  entry.details = readEntryMetadata(info);
  if (folder->isRecent()) {
    readRecentItem(info, entry);
  }
  entry.setIdentity(readFileIdentity(info));
  if (const auto size = infoUint64(info, G_FILE_ATTRIBUTE_STANDARD_SIZE); size && *size <= G_MAXINT64) {
    entry.size = size;
  }
  entry.contentRevision = readChangeRevision(info);
  entry.modifiedSeconds = infoUint64(info, G_FILE_ATTRIBUTE_TIME_MODIFIED);
  // Unlike g_file_info_get_etag, absent on children GIO could not stat is not a programming error here.
  if (const char* etag = infoString(info, G_FILE_ATTRIBUTE_ETAG_VALUE); etag != nullptr) {
    entry.setEtag(etag);
  }
  return entry;
}
