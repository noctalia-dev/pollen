#pragma once

#include "fs/directory_session.h"
#include "fs/file_icon_source.h"

#include <chrono>
#include <cstdint>
#include <gio/gio.h>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

// The passes that complete a published listing with facts too slow to read while listing. They block, so they run on a
// worker, on copies: DirectorySession applies what they fill in.
namespace luciole {
  // Follows a folder's links, and reads the icons their targets set.
  struct LinkPass {
    std::string folder;
    std::shared_ptr<const std::vector<std::pair<std::size_t, std::string>>> links;
    DirectorySession::LinkTargetCheck linksToDirectory;
    std::unordered_set<std::size_t> directoryLinks;
    std::vector<std::pair<std::string, FileIconSource>> icons;
    std::uint64_t pass = 0;
    bool complete = false;
  };
  void followLinks(LinkPass& job, GCancellable* cancellable);

  // Reads custom folder icons from `begin`, for at most `interval` or one slice of entries.
  struct IconPass {
    std::string folder;
    std::shared_ptr<const std::vector<std::string>> candidates;
    std::size_t begin = 0;
    std::chrono::milliseconds interval{0};
    std::size_t end = 0;
    std::vector<std::pair<std::string, FileIconSource>> icons;
    bool complete = false;
  };
  void readFolderIcons(IconPass& job, GCancellable* cancellable);

  // Sniffs the content types of `names` from `begin`, for about `interval`.
  struct SniffPass {
    std::string folder;
    std::shared_ptr<const std::vector<std::string>> names;
    std::size_t begin = 0;
    std::chrono::milliseconds interval{0};
    std::vector<std::optional<std::string>> types;
  };
  void sniffTypes(SniffPass& job, GCancellable* cancellable);
} // namespace luciole
