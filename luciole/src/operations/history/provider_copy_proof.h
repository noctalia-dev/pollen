#pragma once

#include "fs/cancel_token.h"
#include "fs/file_error.h"
#include "fs/gio_interop.h"
#include "fs/location.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace luciole::provider_history {
  struct Budget {
    std::size_t entries = 16384;
    std::uint64_t bytes = 256 * 1024 * 1024;
  };
  struct Tree {
    std::map<std::string, std::string> attributes;
    std::string digest;
    std::string name;
    std::vector<Tree> children;
    bool directory = false;
    bool operator==(const Tree&) const = default;
  };
  // A folder by identity, mode and owner. Its entries and modification time may change.
  struct DirectoryProof {
    Location location;
    std::map<std::string, std::string> attributes;
  };
  // Takes ownership of `raw`.
  [[noreturn]] void fail(GError* raw);
  // Whether a failure means the recorded state is gone, so the history cannot be replayed again.
  bool invalidates(const FileError& error);
  void check(const CancelToken& token);
  GioPtr<GFileInfo> info(const Location& location, const CancelToken& token, bool missing = false);
  std::vector<std::string> children(const Location& location, const CancelToken& token, std::size_t limit);
  Tree capture(const Location& location, Budget& budget, const CancelToken& token, unsigned depth = 0);
  void verify(const Location& location, const Tree& tree, const CancelToken& token);
  void remove(const Location& location, const Tree& tree, const CancelToken& token);
  void erase(const Location& location, const CancelToken& token);
  void move(const Location& from, const Location& to, const CancelToken& token);
  void createDirectory(const Location& location, const CancelToken& token);
  // Throws when something has this name.
  void vacant(const Location& location, const CancelToken& token);
  DirectoryProof directoryProof(const Location& location, const CancelToken& token);
  // Compares types, link targets and file contents, but no other attributes.
  bool sameContents(const Tree& first, const Tree& second, bool compareName = true);
  bool overlaps(const Location& first, const Location& second);
} // namespace luciole::provider_history
