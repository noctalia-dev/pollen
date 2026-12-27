#include "fs/session/entry_compare.h"

bool luciole::sameEntry(const DirectoryEntry& left, const DirectoryEntry& right) {
  return left.name == right.name
      && left.type == right.type
      && left.hidden == right.hidden
      && left.symlink == right.symlink
      && left.linksToDirectory == right.linksToDirectory
      && left.size == right.size
      && left.modifiedSeconds == right.modifiedSeconds
      && left.contentRevision == right.contentRevision
      && left.access == right.access
      && left.details == right.details
      && left.displayName() == right.displayName()
      && left.identity() == right.identity()
      && left.etag() == right.etag();
}

bool luciole::sameListing(const DirectoryEntries& a, const DirectoryEntries& b) {
  if (a.size() != b.size() || a.isCatalogue() != b.isCatalogue()) {
    return false;
  }
  if (a.isCatalogue()) {
    const auto& left = *a.catalogue();
    const auto& right = *b.catalogue();
    if (left.device != right.device || left.inode != right.inode || left.names != right.names) {
      return false;
    }
    for (std::size_t i = 0; i < left.items.size(); ++i) {
      const auto& li = left.items[i];
      const auto& ri = right.items[i];
      if (li.id != ri.id
          || li.offset != ri.offset
          || li.length != ri.length
          || li.type != ri.type
          || li.hidden != ri.hidden
          || li.symlink != ri.symlink
          || li.inodeHint != ri.inodeHint
          || a.brief(i).linksToDirectory != b.brief(i).linksToDirectory) {
        return false;
      }
    }
    return true;
  }
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].id != b[i].id || !sameEntry(a[i], b[i])) {
      return false;
    }
  }
  return true;
}
