#pragma once

#include "fs/location.h"

#include <map>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <vector>

namespace luciole {
  // Owner, mode, times and supported attributes of a native folder that a merge removed, for the folder Undo makes in
  // its place.
  class RemovedFolderFacts {
  public:
    // Null for a provider folder.
    static std::shared_ptr<const RemovedFolderFacts> capture(const Location& location);
    // Throws unless the folder at `location` still is `expected`.
    void restore(const Location& location, const struct stat& expected) const;

  private:
    struct stat m_facts{};
    std::map<std::string, std::vector<char>> m_attributes;
  };
} // namespace luciole
