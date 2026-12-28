#pragma once

#include "fs/directory_entries.h"

namespace luciole {
  // Whether both show the same file facts; IDs, icons and media are not compared.
  bool sameEntry(const DirectoryEntry& left, const DirectoryEntry& right);
  // Whether publishing `b` over `a` would change nothing.
  bool sameListing(const DirectoryEntries& a, const DirectoryEntries& b);
} // namespace luciole
