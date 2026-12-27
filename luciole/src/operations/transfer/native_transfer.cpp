#include "operations/transfer/native_transfer.h"

#include "fs/file_error.h"
#include "fs/posix_fd.h"
#include "i18n/i18n.h"
#include "operations/history/copied_move_receipt.h"
#include "operations/transfer/transfer_copy.h"
#include "operations/transfer/transfer_meter.h"
#include "operations/transfer/transfer_staging.h"

#include <algorithm>
#include <fcntl.h>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <sys/stat.h>
#include <tuple>
#include <utility>

namespace {
  using namespace luciole::transfer;

  void guardCopiedMoves(
      Work& work, const std::vector<Source>& sources, const std::vector<bool>& included,
      const std::vector<bool>& processed, const luciole::Location& destination
  ) {
    if (!work.prepareCopiedMove) {
      return;
    }
    struct Root {
      luciole::Location source, destination;
      bool folder;
    };
    std::vector<Root> roots;
    for (std::size_t i = 0; i < sources.size(); ++i) {
      if (processed[sources[i].index] || included[i]) {
        continue;
      }
      if (roots.size() == 4096) {
        work.prepareCopiedMove = {};
        return;
      }
      roots.push_back({sources[i].location, destination.child(sources[i].name), S_ISDIR(sources[i].metadata.st_mode)});
    }
    work.prepareCopiedMove = [prepare = std::move(work.prepareCopiedMove), roots = std::move(roots),
                              parent = work.copiedMergeParent, checked = false, independent = true](
                                 const Source& source, const luciole::Location& target, int folder, int stage,
                                 bool replacing
                             ) mutable -> std::shared_ptr<const luciole::CopiedMoveEffect> {
      const auto overlap = [](const auto& a, const auto& b) {
        return luciole::transferLocationsEqual(a, b)
            || luciole::transferLocationInside(a, b)
            || luciole::transferLocationInside(b, a);
      };
      if (!checked) {
        checked = true;
        for (std::size_t i = 0; i < roots.size() && independent; ++i) {
          for (const auto& other : roots) {
            if (overlap(roots[i].source, other.destination)) {
              independent = false;
            }
          }
          for (std::size_t j = 0; j < i && independent; ++j) {
            if (overlap(roots[i].source, roots[j].source)) {
              independent = false;
            }
            if (overlap(roots[i].destination, roots[j].destination)
                && !(
                    roots[i].folder
                    && roots[j].folder
                    && roots[i].destination == roots[j].destination
                    && parent
                    && parent(roots[i].destination)
                )) {
              independent = false;
            }
          }
        }
      }
      return independent ? prepare(source, target, folder, stage, replacing) : nullptr;
    };
  }

  // Returns true when moving `source` to `destination` will stay on one mount and rename without streaming bytes.
  bool sameMountRename(
      const Source& source, const struct stat& destStat, int destFd, luciole::TransferAction action,
      std::map<std::string, bool>& parentSameMount
  ) {
    if (action != luciole::TransferAction::Move || source.metadata.st_dev != destStat.st_dev) {
      return false;
    }
    if (destFd < 0) {
      return true;
    }
    // Cache by parent path rather than (st_dev, st_ino) because bind mounts share device and inode but differ in mount
    // ID.
    if (const auto found = parentSameMount.find(source.parentPath); found != parentSameMount.end()) {
      return found->second;
    }
    bool same = true;
    const luciole::Fd parentFd(::open(source.parentPath.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
    if (parentFd.valid()) {
      try {
        same = luciole::sameMount(parentFd.get(), destFd);
      } catch (const luciole::FileErrorException&) {
        same = false;
      }
    }
    parentSameMount.emplace(source.parentPath, same);
    return same;
  }
} // namespace

luciole::FileError luciole::transferCancelledError() {
  return {.kind = luciole::FileErrorKind::Cancelled, .message = i18n::tr("transfer.service.cancelled")};
}

// Removes the sources still waiting for a durability flush. Earlier batches may have completed items after their
// outcome was recorded, so moves refresh every attempted item.
void luciole::NativeTransfer::finish(TransferAction action, Work& work, std::vector<TransferResult>& outcomes) {
  flushMoves(work);
  if (!work.writeback.finish() && action != TransferAction::Move) {
    return;
  }
  for (const auto& node : m_nodes) {
    if (node && node->attempted) {
      outcomes.at(node->source.index) = snapshot(*node);
    }
  }
}

std::vector<luciole::TransferResult> luciole::NativeTransfer::retry(
    std::vector<TransferResult> outcomes, TransferAction action, Work& work, TransferMeter& meter
) {
  for (const auto& node : m_nodes) {
    if (node) {
      execute(*node, action, work, true);
      outcomes.at(node->source.index) = snapshot(*node);
    }
    meter.completed().fetch_add(1);
  }
  finish(action, work, outcomes);
  return outcomes;
}

std::vector<luciole::TransferResult>
luciole::NativeTransfer::run(const TransferRequest& request, Work& work, TransferMeter& meter) {
  std::vector<luciole::TransferResult> outcomes;
  outcomes.reserve(request.sources.size());
  for (const auto& source : request.sources) {
    outcomes.emplace_back(source, TransferOutcome::Failed);
  }
  std::vector<bool> processed(outcomes.size(), false);
  m_nodes.resize(outcomes.size());
  try {
    const auto path = request.destination.nativePath();
    if (!path) {
      luciole::throwFileError(luciole::FileErrorKind::Unsupported, i18n::tr("transfer.service.remote-destination"));
    }
    auto destination = opened(::open(path->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
    auto binding =
        std::make_shared<const Destination>(Destination{request.destination, luciole::statFd(destination.get()), {}});
    std::vector<Source> sources;
    for (std::size_t index = 0; index < request.sources.size(); ++index) {
      const auto& location = request.sources[index];
      try {
        work.check();
        const auto sourcePath = location.nativePath();
        if (!sourcePath) {
          luciole::throwFileError(luciole::FileErrorKind::Unsupported, i18n::tr("transfer.service.remote-source"));
        }
        const std::filesystem::path source(*sourcePath);
        const auto name = source.filename().native();
        if (name.empty() || name == "." || name == "..") {
          luciole::throwFileError(luciole::FileErrorKind::InvalidArgument, i18n::tr("transfer.service.root-source"));
        }
        auto parent = opened(::open(source.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
        const auto metadata = info(parent.get(), name);
        sources.push_back(
            {index, location, luciole::Fd{}, name, metadata, source.parent_path().native(),
             luciole::statFd(parent.get())}
        );
      } catch (const TransferCancelled&) {
        outcomes[index] = {location, TransferOutcome::Cancelled, transferCancelledError()};
        processed[index] = true;
        meter.completed().fetch_add(1);
      } catch (const std::exception&) {
        outcomes[index] = {location, TransferOutcome::Failed, luciole::currentFileError()};
        processed[index] = true;
        meter.completed().fetch_add(1);
      }
    }
    std::set<std::pair<dev_t, ino_t>> selectedDirectories;
    for (const auto& source : sources) {
      if (request.action != luciole::TransferAction::Link && S_ISDIR(source.metadata.st_mode)) {
        selectedDirectories.emplace(source.metadata.st_dev, source.metadata.st_ino);
      }
    }
    std::set<std::tuple<dev_t, ino_t, std::string>> seen;
    std::vector<bool> included(sources.size(), false);
    // Classify overlaps before any selected parent is moved or removed.
    for (std::size_t i = 0; i < sources.size(); ++i) {
      auto& source = sources[i];
      try {
        work.check();
        source.parent = openSourceParent(source);
        const auto parentInfo = source.parentMetadata;
        included[i] = !seen.emplace(parentInfo.st_dev, parentInfo.st_ino, source.name).second;
        auto current = opened(::fcntl(source.parent.get(), F_DUPFD_CLOEXEC, 0));
        for (std::size_t depth = 0; !included[i] && !selectedDirectories.empty(); ++depth) {
          work.check();
          if (depth >= 65536) {
            luciole::throwFileError(
                luciole::FileErrorKind::Unsupported, i18n::tr("transfer.service.ancestry-too-deep")
            );
          }
          const auto here = luciole::statFd(current.get());
          if (selectedDirectories.contains({here.st_dev, here.st_ino})) {
            included[i] = true;
            break;
          }
          // O_PATH needs only search access through ancestors, not permission to list them.
          auto parent = opened(::openat(current.get(), "..", O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
          if (luciole::sameIdentity(here, luciole::statFd(parent.get()))) {
            break;
          }
          current = std::move(parent);
        }
      } catch (const TransferCancelled&) {
        outcomes[source.index] = {source.location, TransferOutcome::Cancelled, transferCancelledError()};
        processed[source.index] = true;
        meter.completed().fetch_add(1);
      } catch (const std::exception&) {
        outcomes[source.index] = {source.location, TransferOutcome::Failed, luciole::currentFileError()};
        processed[source.index] = true;
        meter.completed().fetch_add(1);
      }
      source.parent = luciole::Fd{};
    }

    guardCopiedMoves(work, sources, included, processed, binding->location);

    std::set<std::size_t> predictedRenames;
    if (meter.estimating()) {
      luciole::SourceEstimate initial;
      std::vector<luciole::Location> dirsToMeasure;
      std::map<std::string, bool> parentSameMount;
      for (std::size_t i = 0; i < sources.size(); ++i) {
        const auto& source = sources[i];
        if (processed[source.index] || included[i]) {
          continue;
        }
        if (sameMountRename(source, binding->metadata, destination.get(), request.action, parentSameMount)) {
          predictedRenames.insert(source.index);
          continue;
        }
        if (S_ISDIR(source.metadata.st_mode)) {
          dirsToMeasure.push_back(source.location);
        } else {
          ++initial.files;
          if (S_ISREG(source.metadata.st_mode) && source.metadata.st_size >= 0) {
            initial.addBytes(static_cast<std::uint64_t>(source.metadata.st_size));
          } else if (!S_ISLNK(source.metadata.st_mode)) {
            initial.partial = true;
          }
        }
      }
      meter.measure(dirsToMeasure, work.token, work.pause, initial);
    }

    for (std::size_t i = 0; i < sources.size(); ++i) {
      auto& source = sources[i];
      if (processed[source.index]) {
        continue;
      }
      meter.setCurrentName(source.location.displayName().value_or(std::string{}));
      // Only invalidate exact totals when a source that was excluded as a predicted same-mount rename
      // falls back to copying (not when an already-measured cross-mount source gets its expected EXDEV).
      if (predictedRenames.contains(source.index)) {
        work.onRenameFallback = [&meter] { meter.renameFellBack(); };
      } else {
        work.onRenameFallback = {};
      }
      try {
        if (included[i]) {
          outcomes[source.index].outcome = TransferOutcome::Skipped;
        } else {
          Source captured{source.index,    source.location,   luciole::Fd{},        source.name,
                          source.metadata, source.parentPath, source.parentMetadata};
          auto node = std::make_shared<Node>(std::move(captured), binding, outcomes[source.index]);
          m_nodes[source.index] = node;
          execute(*node, request.action, work, false);
          outcomes[source.index] = snapshot(*node);
        }
      } catch (const std::exception&) {
        outcomes[source.index].error = luciole::currentFileError();
      }
      work.onRenameFallback = {};
      source.parent = luciole::Fd{};
      processed[source.index] = true;
      meter.completed().fetch_add(1);
    }
    meter.clearCurrentName();
  } catch (const std::exception&) {
    meter.stopEstimating();
    const auto error = luciole::currentFileError();
    for (std::size_t i = 0; i < outcomes.size(); ++i) {
      if (!processed[i]) {
        outcomes[i].error = error;
      }
    }
  }
  finish(request.action, work, outcomes);
  meter.completed().store(outcomes.size());
  return outcomes;
}

std::size_t luciole::NativeTransfer::retryable() const {
  std::size_t count = 0;
  for (const auto& node : m_nodes) {
    if (node) {
      count += retryCount(*node);
    }
  }
  return count;
}

bool luciole::NativeTransfer::hasRetryableSource(std::size_t index) const {
  return index < m_nodes.size() && m_nodes[index] && retryCount(*m_nodes[index]) > 0;
}

std::optional<std::size_t> luciole::NativeTransfer::completedCopies(const std::vector<TransferResult>& outcomes) const {
  std::size_t copied = 0;
  const auto completeCopy = [&](auto&& self, const Node& node) -> bool {
    if (node.result.error
        || (node.result.outcome != TransferOutcome::Copied
            && node.result.outcome != TransferOutcome::Linked
            && node.result.outcome != TransferOutcome::Skipped)) {
      return false;
    }
    if (!node.merging) {
      copied +=
          node.result.outcome == TransferOutcome::Copied || node.result.outcome == TransferOutcome::Linked ? 1 : 0;
    }
    return std::ranges::all_of(node.children, [&](const auto& child) { return self(self, *child); });
  };
  const bool copiesComplete = std::ranges::all_of(
                                  outcomes,
                                  [](const auto& result) {
                                    return !result.error
                                        && (result.outcome == TransferOutcome::Copied
                                            || result.outcome == TransferOutcome::Linked
                                            || result.outcome == TransferOutcome::Skipped);
                                  }
                              )
      && std::ranges::all_of(m_nodes, [&](const auto& node) { return !node || completeCopy(completeCopy, *node); });
  return copiesComplete ? std::optional(copied) : std::nullopt;
}

std::optional<luciole::NativeTransfer::MoveCounts>
luciole::NativeTransfer::completedMoves(const std::vector<TransferResult>& outcomes) const {
  MoveCounts counts;
  const auto countMove = [&](auto&& self, const Node& node) -> bool {
    if (node.result.error
        || (node.result.outcome != TransferOutcome::Moved && node.result.outcome != TransferOutcome::Skipped)) {
      return false;
    }
    if (node.result.outcome == TransferOutcome::Moved) {
      node.merging ? ++counts.merged : ++counts.items;
    }
    return std::ranges::all_of(node.children, [&](const auto& child) { return self(self, *child); });
  };
  const bool complete =
      std::ranges::all_of(
          outcomes,
          [](const auto& result) {
            return !result.error
                && (result.outcome == TransferOutcome::Moved || result.outcome == TransferOutcome::Skipped);
          }
      )
      && std::ranges::all_of(m_nodes, [&](const auto& node) { return !node || countMove(countMove, *node); });
  return complete ? std::optional(counts) : std::nullopt;
}
