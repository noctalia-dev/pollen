#pragma once

#include "fs/directory_entries.h"
#include "fs/gio_interop.h"

#include <cstdint>
#include <gio/gio.h>
#include <memory>
#include <string>

namespace luciole {
  // The GIO attributes readEntry() needs for every fact of a child of `folder`.
  std::string listingAttributes(const Location& folder, bool local, bool network);
  // The same for a catalogue row, which only shows the optional columns in `details`.
  std::string rowAttributes(std::uint8_t details, bool network);
  // The entry's ID is 0; the session assigns it.
  DirectoryEntry
  readEntry(GFileInfo* info, const std::shared_ptr<const Location>& folder, FileIconPool& icons, bool local);
} // namespace luciole
