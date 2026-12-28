#include "operations/transfer/provider_device_upload.h"

#include "fs/file_error.h"
#include "fs/posix_fd.h"
#include "fs/transfer_types.h"
#include "i18n/i18n.h"
#include "operations/transfer/provider_node.h"
#include "operations/transfer/provider_tree.h"
#include "operations/transfer/transfer_staging.h"

#include <optional>

using namespace luciole::provider_tree;

void luciole::uploadToDevice(
    ProviderNode& node, const Location& target, GFileInfo* parent, GFileInfo* existing, TransferAction action,
    const CancelToken& token, std::atomic<std::uint64_t>& bytes, const transfer::Work* observers
) {
  auto* operationHistory = observers ? observers->operationHistory : nullptr;
  std::size_t count = 0;
  auto source = capture(node.source, token, count, 0, listedFacts(node.source, node.captured.get()));
  unchanged(node.captured.get(), source.captured.get());
  validateDeviceTree(source, target, token);
  std::optional<Location> stage;
  std::optional<Tree> prepared, previous;
  std::optional<Location> recovery;
  bool verified = false;
  const auto validateParent = [&] { unchanged(parent, info(node.parent, token).get(), false); };
  try {
    if (!node.source.isNative() || existing) {
      GError* error = nullptr;
      const luciole::GString path(g_dir_make_tmp("luciole-mtp-XXXXXX", &error));
      if (!path) {
        fail(error);
      }
      stage = Location::fromPath(path.get());
      std::atomic<std::uint64_t> preparationBytes{0};
      const auto incoming = stage->child("incoming");
      mkdir(incoming, token);
      const auto item = incoming.child(*source.source.basename());
      copy(source, item, token, preparationBytes, {.privatePreparation = true});
      validate(source, token);
      count = 0;
      prepared = capture(item, token, count);
      if (existing) {
        count = 0;
        previous = capture(target, token, count);
        unchanged(existing, previous->captured.get());
        const auto folder = stage->child("previous");
        mkdir(folder, token);
        recovery = folder.child(*target.basename());
        copy(*previous, *recovery, token, preparationBytes, {.privatePreparation = true});
        validate(*previous, token);
      }
    }
    validate(source, token);
    if (prepared) {
      validate(*prepared, token);
    }
    validateParent();
    if (previous) {
      validate(*previous, token);
      check(token);
      // Once deletion is attempted, the original device object may be gone. Keep its local copy on any failure.
      node.published = true;
      removeSource(*previous, token);
      validateParent();
    }
    if (info(target, token, true)) {
      fail(FileErrorKind::Changed, "transfer.provider.previous-changed");
    }
    Tree written{target, {}, {}};
    copy(
        prepared ? *prepared : source, target, token, bytes,
        {.observers = observers, .written = &written, .publicationStarted = &node.published}
    );
    node.result.destination = target;
    validate(written, token);
    validate(source, token);
    validateParent();
    node.destinationStamp.reset(g_file_info_dup(written.captured.get()));
    verified = true;
    if (operationHistory && !node.inCreated) {
      auto operation = operationHistory->prepareProvider(node.source, target, target);
      validate(written, token);
      operationHistory->published(operation);
    }
    if (action == TransferAction::Move) {
      validate(written, token);
      removeSource(source, token);
      if (operationHistory) {
        operationHistory->sourceRemoved(source.source);
      }
    }
    node.result.outcome = action == TransferAction::Move ? TransferOutcome::Moved : TransferOutcome::Copied;
    node.result.error.reset();
  } catch (...) {
    auto error = currentFileError();
    if (node.published) {
      node.result.destination = target;
      if (!verified) {
        error.message = withPathNote(error.message, "transfer.provider.device-publication-uncertain", target.uri());
      }
    }
    if (stage) {
      if (existing && node.published) {
        error.message = withPathNote(error.message, "transfer.provider.previous-remains", recovery->uri());
      } else {
        try {
          cleanup(*stage);
        } catch (...) {
          error.message = withPathNote(error.message, "transfer.provider.staging-remains", stage->uri());
        }
      }
    }
    throw FileErrorException(std::move(error));
  }
  if (stage) {
    try {
      cleanup(*stage);
    } catch (...) {
      auto error = currentFileError();
      error.message = withPathNote(error.message, "transfer.provider.staging-remains", stage->uri());
      throw FileErrorException(std::move(error));
    }
  }
}
