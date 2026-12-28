#include "operations/transfer/provider_download.h"

#include "fs/file_error.h"
#include "fs/posix_fd.h"
#include "fs/transfer_types.h"
#include "i18n/i18n.h"
#include "operations/transfer/provider_node.h"
#include "operations/transfer/provider_tree.h"
#include "operations/transfer/transfer_staging.h"

#include <fcntl.h>
#include <optional>

using namespace luciole::provider_tree;

void luciole::downloadItem(
    ProviderNode& node, const Location& target, GFileInfo* parentInfo, GFileInfo* existing, bool copiedMove,
    transfer::Work& work
) {
  const auto parent = checkedFd(::open(node.parent.nativePath()->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
  const auto parentStamp = statFd(parent.get());
  auto& volume = work.writeback.observe(parent.get(), parentStamp.st_dev, copiedMove || existing);
  const auto name = *target.basename();
  const auto previous = existing ? std::optional(transfer::info(parent.get(), name)) : std::nullopt;
  if (work.checkpointCopy) {
    work.checkpointCopy(target, previous.has_value());
  }
  transfer::Stage stage(parent.get(), work);
  try {
    std::size_t count = 0;
    auto tree = capture(node.source, work.token, count, 0, listedFacts(node.source, node.captured.get()));
    copy(tree, node.parent.child(stage.name()).child("item"), work.token, work.bytes, {.observers = &work});
    validate(tree, work.token);
    const auto staged = node.inCreated && work.operationHistory && !copiedMove
        ? std::optional(transfer::info(stage.fd(), "item"))
        : std::nullopt;
    const auto validateDestination = [&] {
      unchanged(parentInfo, info(node.parent, work.token, false, node.parent.isAdmin()).get(), false);
      const auto current = checkedFd(::open(node.parent.nativePath()->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
      if (!sameIdentity(parentStamp, statFd(current.get()))) {
        throwFileError(FileErrorKind::Changed, i18n::tr("transfer.provider.destination-changed"));
      }
      const auto stageNow = transfer::directory(parent.get(), stage.name());
      if (!sameIdentity(statFd(stage.fd()), statFd(stageNow.get()))) {
        throwFileError(FileErrorKind::Changed, i18n::tr("transfer.provider.staging-changed"));
      }
    };
    validateDestination();
    if (previous) {
      unchanged(existing, info(target, work.token).get());
      transfer::requireUnchanged(*previous, transfer::info(parent.get(), name));
      work.writeback.flush(volume);
    }
    auto proof = work.prepareCopy
        ? work.prepareCopy(node.sourceIndex, target, parent.get(), stage.fd(), previous.has_value())
        : nullptr;
    auto* history = node.inCreated ? nullptr : work.operationHistory;
    auto operation = history ? history->prepareNative(node.source, target, stage.fd(), "item") : nullptr;
    work.check();
    validateDestination();
    if (previous) {
      transfer::requireUnchanged(*previous, transfer::info(parent.get(), name));
    }
    const auto placed = previous ? renameExchange(stage.fd(), "item", parent.get(), name.c_str())
                                 : renameNoReplace(stage.fd(), "item", parent.get(), name.c_str());
    if (placed != 0) {
      transfer::fail("transfer.provider.publish-failed");
    }
    node.published = true;
    node.result.destination = target;
    work.writeback.published(volume, node.result, copiedMove);
    if (staged) {
      struct stat current{};
      if (::fstatat(parent.get(), name.c_str(), &current, AT_SYMLINK_NOFOLLOW) == 0
          && sameRenamedRevision(*staged, current, previous.has_value())) {
        node.publication = std::make_unique<struct stat>(current);
      }
    }
    if (previous) {
      if (volume.removable) {
        stage.flushReplacement(work.writeback, volume);
      }
      if (!transfer::sameContent(*previous, transfer::info(stage.fd(), "item"))) {
        stage.keepContents();
        throwFileError(FileErrorKind::Changed, i18n::tr("transfer.provider.previous-changed"));
      }
      if (proof) {
        stage.keepContents();
      }
      work.note(transfer::info(stage.fd(), "item"));
    }
    if (proof && work.recordCopy) {
      work.recordCopy(proof, stage.fd());
    }
    if (history) {
      history->published(operation, previous.has_value());
    }
    node.destinationStamp = info(target, work.token);
    if (!stage.clear()) {
      throwFileError(
          FileErrorKind::Other,
          i18n::tr("transfer.provider.staging-cleanup-failed", "path", node.parent.child(stage.name()).uri())
      );
    }
    if (previous) {
      work.writeback.markDirty(&volume, node.result);
    }
    node.result.outcome = TransferOutcome::Copied;
    node.result.error.reset();
  } catch (...) {
    auto error = currentFileError();
    if (!stage.clear()) {
      error.message +=
          " " + i18n::tr("transfer.provider.leftovers-remain", "path", node.parent.child(stage.name()).uri());
    }
    throw FileErrorException(std::move(error));
  }
}
