#pragma once

#include "fs/cancel_token.h"
#include "fs/file_error.h"
#include "fs/gio_interop.h"
#include "fs/location.h"
#include "i18n/i18n.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace luciole::transfer {
  struct Work;
}
// Captured GIO trees and the checked steps a provider transfer takes with them: list, copy, verify and delete.
namespace luciole::provider_tree {
  using Info = GioPtr<GFileInfo>;
  constexpr const char* kAttributes = "standard::type,standard::is-symlink,standard::size,standard::symlink-target,"
                                      "id::file,id::filesystem,etag::value,time::modified,time::modified-usec,access::"
                                      "can-write,access::can-read,access::can-delete,unix::mode";
  // Takes ownership of `raw`.
  [[noreturn]] void fail(GError* raw, const std::string& operation = i18n::tr("transfer.provider.job-title"));
  [[noreturn]] void fail(FileErrorKind kind, std::string_view key);
  // Appends a translated "<data> remains at {path}" note to an error message.
  std::string withPathNote(const std::string& message, std::string_view key, const std::string& path);
  void check(const CancelToken& token);
  // Null for a missing item when `missing` allows it.
  Info info(const Location& location, const CancelToken& token, bool missing = false, bool follow = false);
  // The folder's entries sorted by name, each with its name and `attributes`.
  std::vector<Info> listing(const Location& location, std::string_view attributes, const CancelToken& token);
  // GVfs answers every info query on an MTP or PTP device with a USB request, and a listing already carries the same
  // facts for each entry. Device sources therefore take their facts from listings instead of querying each item, and
  // skip the check just before each copy, since validate() lists the copied tree again afterwards.
  bool trustsListing(const Location& source);
  // A copy of the facts a listing captured for `source`, so a capture does not query the device again.
  Info listedFacts(const Location& source, GFileInfo* captured);
  bool validName(std::string_view name);
  // Throws when the destination's file system cannot hold `name`.
  void destinationName(const Location& parent, std::string_view name);
  bool folder(GFileInfo* value);
  // Throws unless `actual` still describes the item captured as `expected`.
  void unchanged(GFileInfo* expected, GFileInfo* actual, bool content = true);
  // Throws when another drive is mounted at a native folder.
  void requireSameMount(const Location& location);
  void mkdir(const Location& location, const CancelToken& token);
  void rename(const Location& source, const Location& destination, const CancelToken& token);
  void erase(const Location& location, const CancelToken& token);
  void eraseSource(const Location& source, GFileInfo* captured, const CancelToken& token);
  struct Tree {
    Location source;
    Info captured;
    std::vector<Tree> children;
  };
  Tree
  capture(const Location& location, const CancelToken& token, std::size_t& count, unsigned depth = 0, Info listed = {});
  void validate(const Tree& tree, const CancelToken& token, GFileInfo* listed = nullptr);
  struct CopyOptions {
    const transfer::Work* observers = nullptr;
    Tree* written = nullptr;
    bool* publicationStarted = nullptr;
    bool privatePreparation = false;
  };
  // Observers hear about each entry name as it starts and each verified regular file as it finishes.
  // Direct device publication captures the actual written tree, so later validation does not adopt unknown children.
  void copy(
      const Tree& tree, const Location& target, const CancelToken& token, std::atomic<std::uint64_t>& bytes,
      CopyOptions options = {}
  );
  // Reject unsupported names and types throughout a device tree before starting publication.
  void validateDeviceTree(const Tree& tree, const Location& target, const CancelToken& token);
  // Applies the source folder's mode and modified time once its contents are written.
  void copyFolderAttributes(GFileInfo* captured, const Location& target, const CancelToken& token);
  // Deletes the captured items, stopping at the first that changed.
  void removeSource(Tree& tree, const CancelToken& token);
  // Cleanup is limited to a private staging tree owned by this job. It never follows links.
  void cleanup(const Location& location, unsigned depth = 0);
  // Rename-capable providers stage in a private sibling folder and publish by moving out of it.
  struct Staging {
    Location item, previous, folder;

    static Staging create(const Location& parent, const CancelToken& token);
    void discard() const;
  };
} // namespace luciole::provider_tree
