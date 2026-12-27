#include "operations/transfer/provider_transfer.h"

#include "fs/filename.h"
#include "fs/gio_interop.h"
#include "fs/posix_fd.h"
#include "i18n/i18n.h"
#include "operations/history/copy_receipt.h"
#include "operations/history/provider_copy_effect.h"
#include "operations/transfer/provider_device_upload.h"
#include "operations/transfer/provider_download.h"
#include "operations/transfer/provider_node.h"
#include "operations/transfer/provider_remote_history.h"
#include "operations/transfer/provider_tree.h"
#include "operations/transfer/transfer_staging.h"

#include <algorithm>
#include <fcntl.h>
#include <format>
#include <set>
#include <unistd.h>
#include <utility>

namespace {
  using namespace luciole;
  using namespace luciole::provider_tree;
  using Node = ProviderNode;
  constexpr const char* kPublicationFailedKey = "transfer.provider.publish-previous-remains";
  constexpr const char* kReplacementRemainsKey = "transfer.provider.replacement-remains";
  constexpr const char* kPreviousRemainsKey = "transfer.provider.previous-remains";
  std::optional<std::uint64_t> fact(GFileInfo* value, const char* attribute) {
    return g_file_info_has_attribute(value, attribute)
        ? std::optional<std::uint64_t>(g_file_info_get_attribute_uint64(value, attribute))
        : std::nullopt;
  }
  // The local and administrator URI namespaces share one filesystem. Resolve ancestor identities on the
  // worker too, so parent symlinks cannot bypass source-containment checks.
  bool localLocation(const Location& location) { return location.isAdmin() || location.uri().starts_with("file:"); }
  bool adminContains(const Location& ancestor, const Location& descendant, const CancelToken& token) {
    if (!localLocation(ancestor) || !localLocation(descendant)) {
      return false;
    }
    const auto elevated = [](const Location& location) {
      return location.isAdmin() ? location : location.administratorLocation().value_or(location);
    };
    const auto ancestorInfo = info(elevated(ancestor), token);
    const auto identity = readFileIdentity(ancestorInfo.get());
    if (!identity) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.provider.admin-unidentifiable"));
    }
    for (auto current = std::optional(elevated(descendant)); current; current = current->parent()) {
      GError* error = nullptr;
      const Info actual(g_file_query_info(
          gioFile(*current).get(), "id::file,id::filesystem", G_FILE_QUERY_INFO_NONE, gioCancellable(token), &error
      ));
      if (!actual) {
        fail(error);
      }
      if (readFileIdentity(actual.get()) == identity) {
        return true;
      }
    }
    return false;
  }
} // namespace

struct luciole::ProviderTransfer::State {
  TransferRequest request;
  std::optional<Location> exactTarget;
  OperationHistory* operationHistory = nullptr;
  std::vector<std::unique_ptr<Node>> roots;
  std::size_t entries = 0;
  ProviderRemoteHistory remoteHistory{request};
  TransferAction actionFor(const Node& node) const {
    return node.mergeOwner || node.inCreated ? TransferAction::Copy : request.action;
  }
  explicit State(TransferRequest pendingRequest) : request(std::move(pendingRequest)) {}

  std::optional<Tree> stageItem(
      const Node& node, const Location& item, const CancelToken& token, std::atomic<std::uint64_t>& bytes,
      const transfer::Work* observers = nullptr
  ) const {
    if (actionFor(node) == TransferAction::Link) {
      const auto path = transferLinkTarget(node.source, node.parent);
      if (!path) {
        throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.provider.symlink-namespace"));
      }
      GError* error = nullptr;
      if (!g_file_make_symbolic_link(gioFile(item).get(), path->c_str(), gioCancellable(token), &error)) {
        fail(error, i18n::tr("transfer.provider.symlink-failed"));
      }
      unchanged(node.captured.get(), info(node.source, token).get(), false);
      return {};
    }
    std::size_t count = 0;
    auto tree = capture(node.source, token, count, 0, listedFacts(node.source, node.captured.get()));
    copy(tree, item, token, bytes, {.observers = observers});
    validate(tree, token);
    return tree;
  }

  static bool sameRemoteMount(const Node& node, GFileInfo* parent) {
    if (node.source.isNative()
        || node.parent.isNative()
        || transferDeviceSource(node.source)
        || transferDeviceDestination(node.parent)) {
      return false;
    }
    const auto* source = infoString(node.captured.get(), G_FILE_ATTRIBUTE_ID_FILESYSTEM);
    const auto* destination = infoString(parent, G_FILE_ATTRIBUTE_ID_FILESYSTEM);
    return source && destination && *source && std::string_view(source) == destination;
  }
  // A Move within one remote mount renames on the server. GIO's move without fallback renames atomically or changes
  // nothing, so any failure but cancellation returns false and the caller stages a copy instead. History proofs are
  // taken from the source before the rename, since the renamed item is the same object; checked by serverRename in
  // provider_move_history_test.
  bool serverMove(Node& node, GFileInfo* parent, const Location& target, const CancelToken& token) {
    if (actionFor(node) != TransferAction::Move || !sameRemoteMount(node, parent)) {
      return false;
    }
    auto operation = operationHistory ? operationHistory->prepareProvider(node.source, target, node.source) : nullptr;
    auto proof = remoteHistory.prepare(node, target, node.source, false, token);
    unchanged(parent, info(node.parent, token).get(), false);
    unchanged(node.captured.get(), info(node.source, token).get());
    GError* error = nullptr;
    if (!g_file_move(
            gioFile(node.source).get(), gioFile(target).get(),
            static_cast<GFileCopyFlags>(G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_NO_FALLBACK_FOR_MOVE),
            gioCancellable(token), nullptr, nullptr, &error
        )) {
      if (proof) {
        proof->preserveInactive();
      }
      if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
        fail(error);
      }
      g_error_free(error);
      return false;
    }
    // The rename is all there is to do; from here on nothing may report the item as unfinished.
    node.result.destination = target;
    node.published = true;
    if (operationHistory) {
      operationHistory->published(operation);
    }
    remoteHistory.recordRenamed(proof, token);
    node.result.outcome = TransferOutcome::Moved;
    node.result.error.reset();
    return true;
  }
  void completeMove(Tree& tree, const std::shared_ptr<ProviderCopyEffect>& proof, const CancelToken& token) {
    if (proof && remoteHistory.collecting()) {
      proof->beforeSourceRemoval(token);
    }
    removeSource(tree, token);
    if (operationHistory) {
      operationHistory->sourceRemoved(tree.source);
    }
    remoteHistory.recordMoved(proof, token);
  }

  void prepareMerge(Node& node, const Location& target, Info existing, const CancelToken& token) {
    node.merged = true;
    node.result.destination = target;
    node.destinationStamp = std::move(existing);
    if (operationHistory && !node.created) {
      operationHistory->beforeMerge(node.source);
    }
    if (request.action == TransferAction::Move && !node.mergeOwner && remoteHistory.collecting()) {
      node.mergeSource = remoteHistory.prepareMergeSource(node.source, target, token);
    }
    const bool device = trustsListing(node.source);
    for (auto& child : listing(node.source, device ? kAttributes : "", token)) {
      if (++entries > 100000) {
        throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.provider.entry-limit"));
      }
      auto entry =
          std::make_unique<Node>(node.source.child(g_file_info_get_name(child.get())), target, node.sourceIndex);
      entry->mergeOwner = node.mergeSource ? node.mergeSource : node.mergeOwner;
      entry->inCreated = node.created || node.inCreated;
      if (device) {
        entry->captured = std::move(child);
      }
      node.children.push_back(std::move(entry));
    }
  }
  // Device folders publish each item as soon as it is verified, like other file managers: a disconnect keeps the
  // finished files and Retry copies only what is missing. The new folder is then filled like a merge.
  void createForItems(Node& node, const Location& target, const CancelToken& token, transfer::Writeback& writeback) {
    if (operationHistory && !node.inCreated) {
      operationHistory->beforeTransfer(node.source, target);
    }
    const auto parent = checkedFd(::open(node.parent.nativePath()->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    const bool moving = request.action == TransferAction::Move;
    auto& volume = writeback.observe(parent.get(), statFd(parent.get()).st_dev, moving);
    mkdir(target, token);
    node.created = true;
    try {
      if (operationHistory && !moving) {
        node.publication = std::make_unique<struct stat>(transfer::info(parent.get(), *target.basename()));
      }
      prepareMerge(node, target, info(target, token), token);
      writeback.published(volume, node.result, moving);
    } catch (...) {
      auto error = currentFileError();
      node.created = node.merged = false;
      node.children.clear();
      node.result.destination.reset();
      node.destinationStamp.reset();
      try {
        erase(target, CancelToken{});
      } catch (const FileErrorException&) {
        error.message += " " + i18n::tr("transfer.provider.empty-folder-remains", "path", target.uri());
      }
      throw FileErrorException(std::move(error));
    }
  }
  // Pin each created folder through its final attribute update. Only its outermost folder becomes an Undo event.
  void finishCreated(Node& node, const CancelToken& token) {
    const auto& target = *node.result.destination;
    unchanged(node.destinationStamp.get(), info(target, token).get(), false);
    if (!node.publication) {
      copyFolderAttributes(node.captured.get(), target, token);
      return;
    }
    const auto parent = checkedFd(::open(node.parent.nativePath()->c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
    const auto name = *target.basename();
    const auto folder = transfer::directory(parent.get(), name);
    const auto current = statFd(folder.get());
    const auto& initial = *node.publication;
    if (!sameIdentity(initial, current)
        || initial.st_mode != current.st_mode
        || initial.st_uid != current.st_uid
        || initial.st_gid != current.st_gid) {
      node.publication.reset();
    } else {
      copyFolderAttributes(node.captured.get(), target, token);
      *node.publication = statFd(folder.get());
    }
    if (!node.inCreated && operationHistory) {
      const auto proof = operationHistory->prepareNative(node.source, target, parent.get(), name);
      operationHistory->published(proof, false, [&](transfer::Tree& tree) { return node.matchesCreated(tree); });
    }
  }
  // Cut from a device copies every item first, flushes the destination once and only then deletes the sources, so a
  // device item is never removed before its copy is durable.
  void removeCopiedSources(Node& node, const CancelToken& token) {
    const auto refresh = [&node] {
      node.result.children.clear();
      for (const auto& child : node.children) {
        node.result.children.push_back(child->result);
      }
    };
    try {
      for (auto& child : node.children) {
        if (child->result.outcome != TransferOutcome::Copied) {
          continue;
        }
        if (child->created) {
          removeCopiedSources(*child, token);
          unchanged(child->captured.get(), info(child->source, token).get(), false);
        } else {
          unchanged(child->destinationStamp.get(), info(*child->result.destination, token).get());
          unchanged(child->captured.get(), info(child->source, token).get());
        }
        erase(child->source, token);
        child->result.outcome = TransferOutcome::Moved;
      }
    } catch (...) {
      refresh();
      throw;
    }
    refresh();
  }
  void executeMerge(
      Node& node, const CancelToken& token, std::atomic<std::uint64_t>& bytes, const Choose& choose,
      transfer::Work* nativeCopies, transfer::Writeback& writeback, bool retry, unsigned depth
  ) {
    const auto action = actionFor(node);
    if (request.action == TransferAction::Move) {
      requireSameMount(node.source);
    }
    unchanged(node.destinationStamp.get(), info(*node.result.destination, token).get(), false);
    bool complete = true;
    std::optional<FileError> partialError;
    node.result.children.clear();
    for (auto& child : node.children) {
      execute(*child, token, bytes, choose, nativeCopies, writeback, retry, depth + 1);
      node.result.children.push_back(child->result);
      complete &= child->result.outcome == TransferOutcome::Moved
          || child->result.outcome == TransferOutcome::Copied
          || (request.action == TransferAction::Copy && child->result.outcome == TransferOutcome::Skipped);
      // A finished child can carry an error too: one that names files left behind.
      if ((child->result.outcome == TransferOutcome::Partial
           || child->result.outcome == TransferOutcome::Moved
           || child->result.outcome == TransferOutcome::Copied)
          && !partialError
          && child->result.error) {
        partialError = child->result.error;
      }
    }
    if (node.mergeSource) {
      complete &= std::ranges::all_of(node.children, [](const auto& child) { return child->fullyCopied(); });
      if (complete) {
        writeback.flushAllPublished();
        node.mergeSource->retireMergedSource(token);
        node.mergeRetired = true;
        node.result.children.clear();
        for (auto& child : node.children) {
          child->markMoved();
          node.result.children.push_back(child->result);
        }
      }
    } else if (complete && action == TransferAction::Move) {
      if (node.created) {
        finishCreated(node, token);
        writeback.flushAllPublished();
        removeCopiedSources(node, token);
      }
      unchanged(node.captured.get(), info(node.source, token).get(), false);
      eraseSource(node.source, node.captured.get(), token);
      if (operationHistory && !node.created) {
        operationHistory->removedMerge(node.source);
      }
    } else if (complete && action == TransferAction::Copy) {
      unchanged(node.captured.get(), info(node.source, token).get());
      if (node.created) {
        finishCreated(node, token);
      }
    }
    node.result.outcome = complete ? (action == TransferAction::Move ? TransferOutcome::Moved : TransferOutcome::Copied)
                                   : TransferOutcome::Partial;
    node.result.error = partialError ? partialError
        : complete                   ? std::nullopt
                                     : std::optional(
                                           FileError{
                                               FileErrorKind::Other,
                                               i18n::tr(node.mergeSource ? Node::kRetainedMergeSourceKey : Node::kIncompleteMergeKey)
                                           }
                                       );
  }

  bool resolveConflict(
      Node& node, const std::string& name, Location& target, Info& existing, GFileInfo* parent,
      const CancelToken& token, const Choose& choose
  ) {
    const auto action = actionFor(node);
    const bool folders = folder(node.captured.get()) && folder(existing.get());
    const auto choice = choose(
        {.id = 0,
         .source = node.source,
         .destination = target,
         .name = *target.displayName(),
         .sourceDirectory = folder(node.captured.get()),
         .destinationDirectory = folder(existing.get()),
         .sourceSize = folder(node.captured.get())
             ? std::nullopt
             : std::optional<std::uint64_t>(g_file_info_get_size(node.captured.get())),
         .destinationSize =
             folder(existing.get()) ? std::nullopt : std::optional<std::uint64_t>(g_file_info_get_size(existing.get())),
         .sourceModified = fact(node.captured.get(), G_FILE_ATTRIBUTE_TIME_MODIFIED),
         .destinationModified = fact(existing.get(), G_FILE_ATTRIBUTE_TIME_MODIFIED),
         .canMerge = action != TransferAction::Link && request.allowMerge && folders,
         .canApplyToAll = false,
         .scopeLabel = {}}
    );
    check(token);
    unchanged(node.captured.get(), info(node.source, token).get(), action != TransferAction::Link);
    unchanged(existing.get(), info(target, token).get());
    unchanged(parent, info(node.parent, token, false, node.parent.isAdmin()).get(), false);
    if (choice == TransferConflictChoice::Cancel) {
      throwFileError(FileErrorKind::Cancelled, i18n::tr("transfer.provider.cancelled"));
    }
    if (choice == TransferConflictChoice::Skip) {
      node.result.outcome = TransferOutcome::Skipped;
      return false;
    }
    if (choice == TransferConflictChoice::KeepBoth) {
      // Retry name selection with the captured source; an occupied slot prompts again.
      for (std::uint64_t index = 1; index <= 10000; ++index) {
        const auto stem = filenameStemLength(name, folder(node.captured.get()));
        target = node.parent.child(name.substr(0, stem) + std::format(" ({})", index) + name.substr(stem));
        existing = info(target, token, true);
        if (!existing) {
          break;
        }
      }
      if (existing) {
        throwFileError(FileErrorKind::Exists, i18n::tr("transfer.provider.no-free-name"));
      }
    } else if (
        choice == TransferConflictChoice::Merge && action != TransferAction::Link && request.allowMerge && folders
    ) {
      prepareMerge(node, target, std::move(existing), token);
    } else if (choice != TransferConflictChoice::Replace) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.provider.conflict-unavailable"));
    }
    return true;
  }

  static void validateMoveSource(const Node& node, TransferAction action) {
    if (action != TransferAction::Move) {
      return;
    }
    const bool denied = infoBoolean(node.captured.get(), G_FILE_ATTRIBUTE_ACCESS_CAN_DELETE) == false;
    if ((transferDeviceDestination(node.parent)
         && transferDeviceSource(node.source)
         && (node.source.parent()->isDeviceRoot() || denied))
        || (node.source.uri().starts_with("afc:") && denied)) {
      fail(FileErrorKind::Denied, "transfer.provider.device-source-protected");
    }
  }
  // Stages the whole item out of sight in the destination, then renames it to its final name.
  void publishStaged(
      Node& node, const Location& target, GFileInfo* parent, GFileInfo* existing, const CancelToken& token,
      std::atomic<std::uint64_t>& bytes, transfer::Work* nativeCopies, transfer::Writeback& writeback
  ) {
    const auto action = actionFor(node);
    Fd nativeParent;
    transfer::Writeback::Volume* volume = nullptr;
    if (const auto path = node.parent.nativePath()) {
      nativeParent = checkedFd(::open(path->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
      volume = &writeback.observe(
          nativeParent.get(), statFd(nativeParent.get()).st_dev, request.action == TransferAction::Move || existing
      );
    }
    const auto validateParent = [&] {
      unchanged(parent, info(node.parent, token, false, node.parent.isAdmin()).get(), false);
      if (nativeParent.valid()) {
        struct stat current{};
        if (::stat(node.parent.nativePath()->c_str(), &current) != 0
            || !sameIdentity(current, statFd(nativeParent.get()))) {
          fail(FileErrorKind::Changed, "transfer.provider.destination-publish-changed");
        }
      }
    };
    const auto stage = Staging::create(node.parent, token);
    bool retain = false;
    std::shared_ptr<ProviderCopyEffect> remoteProof;
    try {
      const auto &item = stage.item, &backup = stage.previous;
      auto tree = stageItem(node, item, token, bytes, nativeCopies);
      remoteProof = remoteHistory.prepare(node, target, item, existing != nullptr, token);
      auto operation = operationHistory ? operationHistory->prepareProvider(node.source, target, item) : nullptr;
      validateParent();
      if (existing) {
        if (volume) {
          writeback.flush(*volume);
          validateParent();
        }
        unchanged(existing, info(target, token).get());
        rename(target, backup, token);
      }
      try {
        rename(item, target, token);
      } catch (...) {
        if (existing) {
          try {
            rename(backup, target, CancelToken{});
          } catch (...) {
            retain = true;
            node.published = true;
            node.result.destination = backup;
            throwFileError(FileErrorKind::Other, i18n::tr(kPublicationFailedKey, "path", stage.folder.uri()));
          }
        }
        throw;
      }
      node.result.destination = target;
      node.published = true;
      if (volume) {
        writeback.published(*volume, node.result, request.action == TransferAction::Move);
      }
      node.destinationStamp = info(target, token);
      if (volume && (action == TransferAction::Move || (existing && volume->removable))) {
        writeback.flush(*volume);
        validateParent();
        unchanged(node.destinationStamp.get(), info(target, token).get());
        if (tree && action == TransferAction::Move) {
          validate(*tree, token);
        }
      }
      if (operationHistory) {
        operationHistory->published(operation);
      }
      if (remoteProof && remoteHistory.collecting()) {
        try {
          remoteProof->published(token, existing ? std::optional(backup) : std::nullopt);
          if (action != TransferAction::Move) {
            remoteHistory.record(std::move(remoteProof));
          }
        } catch (const FileErrorException& error) {
          remoteHistory.disable();
          if (existing) {
            retain = true;
            throwFileError(
                error.error().kind, withPathNote(error.error().message, kReplacementRemainsKey, stage.folder.uri())
            );
          }
        }
      }
      if (action == TransferAction::Move) {
        completeMove(*tree, remoteProof, token);
      }
      node.result.outcome = action == TransferAction::Move ? TransferOutcome::Moved
          : action == TransferAction::Link                 ? TransferOutcome::Linked
                                                           : TransferOutcome::Copied;
      node.result.error.reset();
      try {
        stage.discard();
      } catch (const FileErrorException& error) {
        // The item itself is done, so the leftovers are only a note.
        node.result.error =
            FileError{error.error().kind, i18n::tr("transfer.provider.leftovers-remain", "path", stage.folder.uri())};
      }
      if (volume && (action == TransferAction::Move || existing)) {
        writeback.markDirty(*volume, node.result);
      }
    } catch (...) {
      if (remoteProof && action == TransferAction::Move) {
        remoteProof->preserveInactive();
      }
      auto error = currentFileError();
      // After publication the stage holds the only copy of a replaced destination.
      if (!retain && node.published && existing) {
        retain = true;
        error.message = withPathNote(error.message, kPreviousRemainsKey, stage.folder.uri());
      }
      if (!retain) {
        try {
          stage.discard();
        } catch (...) {
          throwFileError(
              FileErrorKind::Other, withPathNote(error.message, "transfer.provider.staging-remains", stage.folder.uri())
          );
        }
      }
      throw FileErrorException(error);
    }
  }
  void execute(
      Node& node, const CancelToken& token, std::atomic<std::uint64_t>& bytes, const Choose& choose,
      transfer::Work* nativeCopies, transfer::Writeback& writeback, bool retry, unsigned depth = 0
  ) {
    if (retry) {
      if (node.retries() == 0) {
        return;
      }
    } else if (
        (node.published && !node.merged)
        || node.result.outcome == TransferOutcome::Copied
        || node.result.outcome == TransferOutcome::Moved
        || node.result.outcome == TransferOutcome::Linked
        || node.result.outcome == TransferOutcome::Skipped
    ) {
      return;
    }
    const bool alreadyMerged = node.merged;
    const auto action = actionFor(node);
    node.result.retryable = false;
    node.result.error.reset();
    try {
      check(token);
      if (depth > 128) {
        fail(FileErrorKind::Unsupported, "transfer.provider.depth-limit");
      }
      if (!node.captured || !trustsListing(node.source)) {
        auto source = info(node.source, token);
        if (node.captured) {
          unchanged(node.captured.get(), source.get(), !node.merged && action != TransferAction::Link);
        } else {
          node.captured = std::move(source);
        }
      }
      validateMoveSource(node, action);
      auto parent = info(node.parent, token, false, node.parent.isAdmin());
      if (g_file_info_get_file_type(parent.get()) != G_FILE_TYPE_DIRECTORY
          || (readIsSymlink(parent.get()) && !node.parent.isAdmin())) {
        throwFileError(FileErrorKind::NotDirectory, i18n::tr("transfer.provider.not-folder"));
      }
      if (g_file_info_has_attribute(parent.get(), G_FILE_ATTRIBUTE_ACCESS_CAN_WRITE)
          && !g_file_info_get_attribute_boolean(parent.get(), G_FILE_ATTRIBUTE_ACCESS_CAN_WRITE)) {
        throwFileError(FileErrorKind::ReadOnly, i18n::tr("transfer.provider.read-only"));
      }
      const bool administrator = node.source.isAdmin() || node.parent.isAdmin();
      if ((action != TransferAction::Link
           && (transferLocationsEqual(node.source, node.parent)
               || (folder(node.captured.get()) && transferLocationInside(node.parent, node.source))))
          || (administrator && folder(node.captured.get()) && adminContains(node.source, node.parent, token))) {
        fail(FileErrorKind::WouldRecurse, "transfer.provider.into-itself");
      }
      auto name = exactTarget && depth == 0 ? exactTarget->basename() : node.source.basename();
      if (!name || !validName(*name)) {
        fail(FileErrorKind::InvalidArgument, "transfer.provider.root-source");
      }
      destinationName(node.parent, *name);
      auto target = node.parent.child(*name);
      const auto linkPath = action == TransferAction::Link ? transferLinkTarget(node.source, target) : std::nullopt;
      const bool sameTarget = transferLocationsEqual(node.source, target)
          || (linkPath && linkPath == transferLinkTarget(target, node.source));
      bool keepBoth = sameTarget && action != TransferAction::Move;
      if (transferLocationsEqual(node.source, target) && action == TransferAction::Move) {
        node.result.outcome = TransferOutcome::Skipped;
        return;
      }
      auto existing = info(target, token, true);
      if (administrator
          && existing
          && readFileIdentity(existing.get())
          && readFileIdentity(existing.get()) == readFileIdentity(node.captured.get())) {
        if (action == TransferAction::Move) {
          node.result.outcome = TransferOutcome::Skipped;
          return;
        }
        keepBoth = true;
      }
      std::uint64_t number = 0;
      while (keepBoth && existing) {
        if (++number > 10000) {
          fail(FileErrorKind::Exists, "transfer.provider.no-free-name");
        }
        const auto stem = filenameStemLength(*name, folder(node.captured.get()));
        target = node.parent.child(name->substr(0, stem) + std::format(" ({})", number) + name->substr(stem));
        existing = info(target, token, true);
      }
      if (administrator && existing && folder(existing.get())) {
        for (const auto& selected : request.sources) {
          if (localLocation(selected) && adminContains(target, selected, token)) {
            fail(FileErrorKind::WouldRecurse, "transfer.provider.destination-contains-source");
          }
        }
      }
      if (existing && !node.merged && !resolveConflict(node, *name, target, existing, parent.get(), token, choose)) {
        return;
      }
      if (!node.merged
          && !existing
          && action != TransferAction::Link
          && node.parent.isNative()
          && folder(node.captured.get())
          && trustsListing(node.source)) {
        createForItems(node, target, token, writeback);
      }
      if (node.merged) {
        executeMerge(node, token, bytes, choose, nativeCopies, writeback, retry && alreadyMerged, depth);
        return;
      }
      if (operationHistory && !node.inCreated) {
        operationHistory->beforeTransfer(node.source, target);
      }
      if (!existing && !administrator && serverMove(node, parent.get(), target, token)) {
        return;
      }
      if (nativeCopies && (request.action == TransferAction::Copy || node.inCreated) && node.parent.isNative()) {
        downloadItem(node, target, parent.get(), existing.get(), request.action == TransferAction::Move, *nativeCopies);
        return;
      }
      if (transferDeviceDestination(node.parent)) {
        if (existing && std::ranges::any_of(request.sources, [&](const Location& selected) {
              return transferLocationsEqual(selected, target) || transferLocationInside(selected, target);
            })) {
          fail(FileErrorKind::WouldRecurse, "transfer.provider.destination-contains-source");
        }
        uploadToDevice(node, target, parent.get(), existing.get(), action, token, bytes, nativeCopies);
        return;
      }
      publishStaged(node, target, parent.get(), existing.get(), token, bytes, nativeCopies, writeback);
    } catch (...) {
      node.result.error = currentFileError();
      node.result.outcome = node.published || node.merged       ? TransferOutcome::Partial
          : node.result.error->kind == FileErrorKind::Cancelled ? TransferOutcome::Cancelled
                                                                : TransferOutcome::Failed;
      node.result.retryable = !node.published
          && !node.merged
          && node.captured
          && node.result.error->kind != FileErrorKind::Changed
          && node.result.error->kind != FileErrorKind::Unsupported
          && node.result.error->kind != FileErrorKind::Cancelled;
    }
  }
};

luciole::ProviderTransfer::ProviderTransfer(TransferRequest request, std::optional<Location> exactTarget)
    : m_state(std::make_unique<State>(std::move(request))) {
  m_state->exactTarget = std::move(exactTarget);
}
luciole::ProviderTransfer::~ProviderTransfer() = default;
bool luciole::ProviderTransfer::hasRetryableSource(std::size_t index) const {
  return index >= m_state->roots.size() || m_state->roots[index]->retries() > 0;
}
std::size_t luciole::ProviderTransfer::retryable() const {
  std::size_t result = 0;
  for (const auto& node : m_state->roots) {
    result += node->retries();
  }
  return result;
}
std::vector<luciole::TransferResult> luciole::ProviderTransfer::run(
    const CancelToken& token, std::atomic<std::uint64_t>& bytes, std::atomic<std::size_t>& completed,
    const Choose& choose, transfer::Work* nativeCopies, bool captureRemoteHistory,
    const std::function<void(std::span<const Location>)>& measure
) {
  auto& state = *m_state;
  state.operationHistory = nativeCopies ? nativeCopies->operationHistory : nullptr;
  const bool retry = !state.roots.empty();
  transfer::Writeback localWriteback;
  auto& writeback = nativeCopies ? nativeCopies->writeback : localWriteback;
  if (!captureRemoteHistory) {
    state.remoteHistory.disable();
  }
  if (!retry) {
    if (captureRemoteHistory) {
      state.remoteHistory.begin();
    }
    for (const auto& source : state.request.sources) {
      state.roots.push_back(std::make_unique<Node>(source, state.request.destination, state.roots.size()));
    }
  }
  std::vector<TransferResult> results;
  results.reserve(state.roots.size());
  // Classify support and duplicate/nested URI coverage once so measurement and execution share the same root set.
  std::vector<bool> supported(state.roots.size(), false);
  std::vector<bool> covered(state.roots.size(), false);
  bool allSupported = true;
  if (!retry && state.request.sources.size() <= 4096) {
    for (std::size_t i = 0; i < state.roots.size(); ++i) {
      supported[i] = transferSupported(state.roots[i]->source, state.roots[i]->parent);
      allSupported &= supported[i];
    }
    std::set<std::string> seen;
    for (std::size_t i = 0; i < state.roots.size(); ++i) {
      if (token.cancelled()) {
        break;
      }
      if (!supported[i]) {
        continue;
      }
      const auto& node = state.roots[i];
      covered[i] = !seen.insert(node->source.uri()).second;
      if (!covered[i] && state.request.action != TransferAction::Link) {
        for (std::size_t j = 0; j < state.roots.size(); ++j) {
          if (j != i && supported[j] && transferLocationInside(node->source, state.roots[j]->source)) {
            covered[i] = true;
            break;
          }
        }
      }
    }
  }
  if (measure) {
    std::vector<Location> uncovered;
    const bool measurable = !retry
        && state.request.action != TransferAction::Link
        && state.request.sources.size() <= 4096
        && !token.cancelled()
        && allSupported;
    if (measurable) {
      uncovered.reserve(state.roots.size());
      for (std::size_t i = 0; i < state.roots.size(); ++i) {
        if (!covered[i]) {
          uncovered.push_back(state.roots[i]->source);
        }
      }
    }
    measure(uncovered);
  }
  for (std::size_t i = 0; i < state.roots.size(); ++i) {
    auto& node = state.roots[i];
    if (retry && node->retries() == 0) {
      completed.fetch_add(1);
      continue;
    }
    try {
      if (state.request.sources.size() > 4096) {
        throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.provider.too-many-sources"));
      }
      if (!transferSupported(node->source, node->parent)) {
        throwFileError(
            FileErrorKind::Unsupported,
            transferDeviceSource(node->source) ? i18n::tr("transfer.provider.device-source")
                                               : i18n::tr("transfer.provider.unsupported-location")
        );
      }
      if (state.request.action == TransferAction::Link && !transferLinkTarget(node->source, node->parent)) {
        throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.provider.symlink-namespace"));
      }
      if (covered[i]) {
        node->result.outcome = TransferOutcome::Skipped;
      } else {
        if (nativeCopies && nativeCopies->nameObserver) {
          if (const auto base = node->source.basename()) {
            nativeCopies->nameObserver(*base);
          }
        }
        state.execute(*node, token, bytes, choose, nativeCopies, writeback, retry);
      }
    } catch (...) {
      node->result.error = currentFileError();
    }
    completed.fetch_add(1);
  }
  const bool failedFlush = writeback.finish();
  for (auto& node : state.roots) {
    if (failedFlush) {
      node->refreshMerge();
    }
    results.push_back(node->result);
  }
  if (!captureRemoteHistory) {
    for (auto& node : state.roots) {
      if (node->mergeRetired) {
        node->releaseMerge();
      }
    }
  }
  return results;
}

std::optional<std::size_t> luciole::ProviderTransfer::completedCopies() const {
  std::size_t count = 0;
  for (const auto& node : m_state->roots) {
    const auto copied = node->copiedCount();
    if (!copied) {
      return std::nullopt;
    }
    count += *copied;
  }
  return count;
}

std::shared_ptr<const luciole::CopyReceipt> luciole::ProviderTransfer::takeCopyReceipt(const CancelToken& token) {
  if (m_state->request.action == TransferAction::Move) {
    return {};
  }
  return m_state->remoteHistory.takeCopyReceipt(completedCopies(), token);
}

std::shared_ptr<const luciole::MoveReceipt> luciole::ProviderTransfer::takeMoveReceipt(const CancelToken& token) {
  if (m_state->request.action != TransferAction::Move) {
    return {};
  }
  std::size_t moved = 0;
  bool complete = true;
  std::vector<std::shared_ptr<ProviderCopyEffect>> mergeSources;
  for (const auto& node : m_state->roots) {
    const auto count = node->moveCount();
    complete &= count.has_value();
    if (count) {
      moved += *count;
    }
    if (node->mergeSource) {
      mergeSources.push_back(node->mergeSource);
    }
    if (node->mergeRetired) {
      node->releaseMerge();
    }
  }
  return m_state->remoteHistory.takeMoveReceipt(complete ? std::optional(moved) : std::nullopt, mergeSources, token);
}
