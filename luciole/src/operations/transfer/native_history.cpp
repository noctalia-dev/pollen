#include "operations/transfer/native_history.h"

#include "fs/file_error.h"
#include "i18n/i18n.h"
#include "operations/history/copied_move_receipt.h"
#include "operations/history/copy_receipt.h"
#include "operations/history/history_revisions.h"
#include "operations/history/move_receipt.h"
#include "operations/history/move_sequence.h"
#include "operations/transfer/transfer_staging.h"

#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>

namespace {
  using namespace luciole;
  Fd copyHistoryParent(const Location& destination) {
    const auto root = destination.nativePath();
    if (!root) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.service.copy-non-native"));
    }
    return checkedFd(::open(root->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
  }
  template <typename T>
  void retainHistoryRecovery(
      const std::vector<T>& items, std::vector<TransferResult>& outcomes, const std::string& fallback,
      std::string_view suffixKey
  ) {
    for (const auto& item : items) {
      for (const auto& location : item.effect->retainForRecovery()) {
        if (item.source < outcomes.size()) {
          auto& result = outcomes[item.source];
          if (!result.error) {
            result.error = FileError{.kind = FileErrorKind::Other, .message = fallback};
          }
          result.error->message += " " + i18n::tr(suffixKey, "path", location.uri());
        }
      }
    }
  }
} // namespace

luciole::NativeMoveHistory::NativeMoveHistory(
    std::size_t limit, CancelToken token, std::shared_ptr<HistoryRevisions> revisions, Location destination,
    const std::vector<Location>& sources
)
    : m_limit(limit), m_collecting(limit != 0), m_token(std::move(token)), m_revisions(std::move(revisions)),
      m_destination(std::move(destination)), m_sources(sources) {}

std::shared_ptr<const luciole::MoveHistoryRoot>
luciole::NativeMoveHistory::sourceRetention(const transfer::Source& source) {
  if (const auto found = m_sourceRoots.find(source.index); found != m_sourceRoots.end()) {
    return found->second;
  }
  // Only empty containers are retained, outside the original selected tree on its own filesystem.
  const auto parent = m_sources.at(source.index).parent();
  if (!parent || !parent->isNative()) {
    throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.service.merge-non-native"));
  }
  auto held = checkedFd(::open(parent->nativePath()->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
  auto retained = std::make_shared<MoveHistoryRoot>(*parent, std::move(held));
  m_sourceRoots.emplace(source.index, retained);
  return retained;
}

std::shared_ptr<const luciole::MoveHistoryRoot>
luciole::NativeMoveHistory::retention(const Location& folder, int parent) {
  if (!m_root) {
    const auto path = m_destination.nativePath();
    if (!path) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.service.move-non-native"));
    }
    m_root = std::make_shared<MoveHistoryRoot>(
        m_destination, checkedFd(::open(path->c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC))
    );
  }
  if (sameMount(m_root->parent.get(), parent)) {
    return m_root;
  }
  for (const auto& effect : m_moves) {
    if (effect->encloses(folder)
        && effect->retentionRoot()
        && sameMount(effect->retentionRoot()->parent.get(), parent)) {
      return effect->retentionRoot();
    }
  }
  // A mounted branch needs retention on its own filesystem, outside its first moved ancestor.
  return std::make_shared<MoveHistoryRoot>(folder, checkedFd(::fcntl(parent, F_DUPFD_CLOEXEC, 0)));
}

std::shared_ptr<const luciole::MoveEffect>
luciole::NativeMoveHistory::contents(std::shared_ptr<const MoveEffect> effect) {
  if (std::ranges::any_of(m_moves, [&](const auto& parent) {
        return (parent->hasContents() && parent->encloses(effect->destination()))
            || effect->encloses(parent->destination());
      })) {
    return effect->captureContents(m_remaining, m_token);
  }
  return effect;
}

void luciole::NativeMoveHistory::attach(transfer::Work& work, bool copied) {
  if (m_collecting) {
    work.copiedMergeParent = [this](const Location& folder) {
      return m_collecting && std::ranges::any_of(m_moves, [&](const auto& effect) {
               return effect->destination() == folder && effect->hasContents();
             });
    };
    work.prepareMerge = [this](const Location& folder) {
      if (!m_collecting) {
        return;
      }
      try {
        for (auto& effect : m_moves) {
          if (effect->encloses(folder) && !effect->hasContents()) {
            effect = effect->captureContents(m_remaining, m_token);
          }
        }
      } catch (const FileErrorException&) {
        m_collecting = false;
      }
    };
    work.recordMove = [this](const transfer::Source& source, const Location& targetLocation, int target, int item) {
      try {
        if (!m_collecting || !room() || item < 0 || !sameIdentity(source.metadata, statFd(item))) {
          m_collecting = false;
          return false;
        }
        m_revisions->renamed(source.metadata, statFd(item));
        m_moves.push_back(contents(
            MoveEffect::capture(
                source.location, targetLocation, source.parent.get(), target, item, m_revisions,
                retention(*targetLocation.parent(), target)
            )
        ));
        return true;
      } catch (const FileErrorException&) {
        m_collecting = false;
        return false;
      }
    };
    work.prepareMove = [this](
                           const transfer::Source& source, const Location& targetLocation, int target
                       ) -> std::shared_ptr<const MoveEffect> {
      if (source.metadata.st_dev != statFd(target).st_dev) {
        return {}; // Expected staged copy/remove, not a failed native proof.
      }
      try {
        if (!sameMount(source.parent.get(), target)) {
          return {};
        }
      } catch (const FileErrorException&) {
        // An unavailable optional mount query must not fail the forward transfer.
      }
      if (m_collecting && room()) {
        try {
          std::vector<std::shared_ptr<const MoveFolder>> folders;
          folders.reserve(m_folders.size());
          for (const auto& folder : m_folders) {
            folders.push_back(folder.effect);
          }
          m_moves = move_sequence::checkpoint(m_moves, targetLocation, m_remaining, m_token, folders);
          auto proof = MoveEffect::prepareReplacement(
              source.location, targetLocation, source.parent.get(), target, m_remaining, m_token, m_revisions,
              retention(*targetLocation.parent(), target)
          );
          if (proof) {
            m_prepared.push_back({proof, source.index});
            return proof;
          }
        } catch (const FileErrorException&) {
        }
      }
      m_collecting = false;
      return {};
    };
    work.discardPreparedMove = [this](const std::shared_ptr<const MoveEffect>& proof) {
      std::erase_if(m_prepared, [&](const auto& prepared) { return prepared.effect == proof; });
    };
    work.recordPreparedMove = [this](const std::shared_ptr<const MoveEffect>& proof) {
      try {
        m_moves.push_back(contents(proof->publishedReplacement()));
      } catch (const FileErrorException&) {
        m_collecting = false;
        throw;
      }
    };
    work.recordMerge = [this](const transfer::Source& source, const Location& folder, int target) {
      if (m_collecting && room() && m_remaining) {
        try {
          auto proof = MoveFolder::retain(
              source.location, source.parent.get(), folder, target, m_token, m_revisions,
              sameMount(source.parent.get(), target) ? retention(folder, target) : sourceRetention(source)
          );
          if (proof) {
            --m_remaining;
            m_folders.push_back({std::move(proof), source.index});
            return true;
          }
        } catch (const FileErrorException&) {
          m_collecting = false;
          // Once source retention committed, its reported recovery path must survive.
          if (::faccessat(source.parent.get(), source.name.c_str(), F_OK, AT_SYMLINK_NOFOLLOW) != 0
              && errno == ENOENT) {
            throw;
          }
        }
      }
      m_collecting = false;
      return false;
    };
  }
  if (!copied) {
    return;
  }
  work.prepareCopiedMove = [this](
                               const transfer::Source& source, const Location& destination, int target, int stage,
                               bool replacing
                           ) -> std::shared_ptr<const CopiedMoveEffect> {
    if (m_collecting && room()) {
      try {
        auto effect = CopiedMoveEffect::prepare(
            source.location, source.parent.get(), destination, target, stage, replacing, m_remaining, m_token,
            m_revisions, retention(*destination.parent(), target)
        );
        m_copied.push_back({effect, source.index});
        return effect;
      } catch (const FileErrorException&) {
      }
    }
    return {};
  };
}

std::shared_ptr<const luciole::MoveReceipt> luciole::NativeMoveHistory::capture(std::size_t items, std::size_t merged) {
  if (!m_collecting || items != m_moves.size() + m_copied.size() || merged != m_folders.size()) {
    return {};
  }
  try {
    std::vector<std::shared_ptr<const MoveFolder>> folders;
    folders.reserve(m_folders.size());
    for (const auto& retained : m_folders) {
      folders.push_back(retained.effect);
    }
    std::vector<std::shared_ptr<const CopyEffect>> copies;
    copies.reserve(m_copied.size());
    for (const auto& item : m_copied) {
      copies.push_back(item.effect->destinationProof());
    }
    auto native = MoveReceipt::capture(m_moves, folders, false, false, m_token, copies);
    if (m_copied.empty()) {
      return native;
    }
    if (!native && (!m_moves.empty() || !folders.empty())) {
      return {};
    }
    std::vector<std::shared_ptr<const CopiedMoveEffect>> effects;
    effects.reserve(m_copied.size());
    for (const auto& item : m_copied) {
      effects.push_back(item.effect);
    }
    return CopiedMoveReceipt::capture(effects, m_token, std::move(native));
  } catch (const FileErrorException&) {
    m_captureFailed = true;
    return {};
  }
}

void luciole::NativeMoveHistory::preserve(std::vector<TransferResult>& outcomes) const {
  retainHistoryRecovery(
      m_copied, outcomes, i18n::tr("transfer.service.move-history-missing"), "transfer.service.inspect-retained"
  );
  const auto incomplete = i18n::tr("transfer.service.undo-incomplete-move");
  retainHistoryRecovery(m_prepared, outcomes, incomplete, "transfer.service.item-retained");
  retainHistoryRecovery(m_folders, outcomes, incomplete, "transfer.service.item-retained");
}

luciole::NativeCopyHistory::NativeCopyHistory(
    std::size_t limit, CancelToken token, std::shared_ptr<HistoryRevisions> revisions, Location destination,
    TransferAction action
)
    : m_limit(limit), m_collecting(limit != 0), m_token(std::move(token)), m_revisions(std::move(revisions)),
      m_destination(std::move(destination)), m_action(action) {}

void luciole::NativeCopyHistory::attach(transfer::Work& work) {
  if (!m_collecting) {
    return;
  }
  work.checkpointCopy = [this](const Location& destination, bool replacing) {
    if (!m_collecting || !replacing) {
      return;
    }
    try {
      m_copies = CopyReceipt::checkpoint(m_copies, destination, m_action, m_token);
    } catch (const FileErrorException&) {
      m_captureFailed = true;
      m_collecting = false;
      m_copies.clear();
    }
  };
  work.prepareCopy = [this](
                         std::size_t source, const Location& destination, int parent, int stage, bool replacing
                     ) -> std::shared_ptr<const CopyEffect> {
    if (m_collecting) {
      try {
        if (m_prepared.size() < m_limit) {
          if (!m_retentionParent.valid()) {
            m_retentionParent = copyHistoryParent(m_destination);
          }
          auto proof = CopyEffect::prepare(destination, parent, stage, replacing, m_remaining, m_token, m_revisions);
          m_prepared.push_back({proof, source});
          return proof;
        }
      } catch (const FileErrorException&) {
        // Optional history must not fail a completed copy or link transfer.
      }
      m_collecting = false;
      m_copies.clear();
    }
    return {};
  };
  work.recordCopy = [this](const std::shared_ptr<const CopyEffect>& prepared, int stage) {
    try {
      m_copies.push_back(prepared->published(stage, m_retentionParent.get()));
      ++m_published;
    } catch (const FileErrorException&) {
      m_collecting = false;
      m_copies.clear();
      if (prepared->replacing()) {
        // Publication already displaced an item; failure to retain it must remain actionable.
        throw;
      }
    }
  };
}

std::shared_ptr<const luciole::CopyReceipt> luciole::NativeCopyHistory::capture(std::optional<std::size_t> items) {
  // A receipt must cover every completed copy, including children of merged folders.
  if (!m_collecting || !items || *items == 0 || *items != m_published) {
    return {};
  }
  try {
    return CopyReceipt::capture(m_copies, m_action, m_token);
  } catch (const FileErrorException&) {
    // Successful effects remain successful if optional history cannot be captured.
    m_captureFailed = true;
    return {};
  }
}

void luciole::NativeCopyHistory::preserve(std::vector<TransferResult>& outcomes) const {
  retainHistoryRecovery(
      m_prepared, outcomes, i18n::tr("transfer.service.undo-incomplete"), "transfer.service.previous-retained"
  );
}
