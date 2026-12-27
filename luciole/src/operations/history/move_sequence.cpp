#include "operations/history/move_sequence.h"

#include "fs/file_error.h"
#include "fs/posix_fd.h"
#include "i18n/i18n.h"
#include "operations/history/copy_history_tree.h"
#include "operations/history/copy_receipt.h"
#include "operations/history/history_revisions.h"

#include <algorithm>
#include <fcntl.h>
#include <map>
#include <set>
#include <string>
#include <utility>

namespace {
  using namespace luciole;
  void check(const CancelToken& token) {
    if (token.cancelled()) {
      throwFileError(FileErrorKind::Cancelled, i18n::tr("transfer.move-sequence.cancelled"));
    }
  }
  void checkReplay(const CancelToken& token) {
    if (token.cancelled()) {
      throwFileError(FileErrorKind::Cancelled, i18n::tr("transfer.move-undo.cancelled"));
    }
  }
  void countTree(const transfer::Tree& tree, std::size_t& remaining, const CancelToken& token, unsigned depth = 0) {
    check(token);
    if (!remaining || depth > 64) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.move-sequence.tree-limit"));
    }
    --remaining;
    for (const auto& child : tree.children) {
      countTree(child, remaining, token, depth + 1);
    }
  }
  Fd directory(int item) {
    return checkedFd(::open(("/proc/self/fd/" + std::to_string(item)).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
  }
  // Finds the folders around `effect` inside the job's own moved, displaced and merged folders, wherever those are now.
  MoveParents sequenceParents(
      const move_sequence::Effects& effects, const MoveEffect& effect, const MoveParents& folderParents,
      const CancelToken& token
  ) {
    auto result = folderParents;
    const auto bind = [&](const Location& location, int held) {
      const auto logical = *location.parent();
      const auto tryRoot = [&](const Location& root, int item) {
        check(token);
        const auto path = pathBelow(root, logical);
        if (!path) {
          return false;
        }
        try {
          auto actual = directory(item);
          for (const auto& name : *path) {
            check(token);
            actual = transfer::directory(actual.get(), name);
          }
          if (sameIdentity(statFd(actual.get()), statFd(held))) {
            result[logical.uri()] = held;
            return true;
          }
        } catch (const FileErrorException& error) {
          if (error.error().kind != FileErrorKind::Missing && error.error().kind != FileErrorKind::NotDirectory) {
            throw;
          }
        }
        return false;
      };
      for (const auto& other : effects) {
        if (S_ISDIR(other->revision().st_mode)
            && tryRoot(other->reversed() ? other->source() : other->destination(), other->item())) {
          return;
        }
        if (other->previous()
            && S_ISDIR(other->previous()->tree()->metadata.st_mode)
            && tryRoot(other->previous()->destination(), other->previous()->item())) {
          return;
        }
      }
    };
    bind(effect.source(), effect.sourceParent());
    bind(effect.destination(), effect.destinationParent());
    if (effect.previous()) {
      bind(effect.previous()->destination(), effect.previous()->parent());
    }
    return result;
  }
  // The displaced item of `effect` with its contents from before or after the job's effects inside it.
  std::shared_ptr<const CopyEffect> displacedVersion(
      const MoveEffect& effect, bool before, HistoryRevisions& revisions, const CancelToken& token,
      const MoveParents& bindings
  ) {
    const auto& previous = effect.previous();
    if (!effect.previousTrees()) {
      previous->validate(token, bindings);
      return previous;
    }
    const auto& trees = *effect.previousTrees();
    CopyHistoryTree draft(*(before ? trees.before : trees.after), trees.changed);
    auto fd = directory(previous->item());
    auto tree = std::make_shared<const transfer::Tree>(draft.finish(fd.get(), ".", revisions, token));
    return previous->withTree(std::move(tree), token, bindings);
  }
} // namespace

luciole::move_sequence::Effects luciole::move_sequence::compose(
    const Effects& effects, bool refresh, const CancelToken& token,
    const std::vector<std::shared_ptr<const CopyEffect>>& copies
) {
  auto result = effects;
  std::size_t remaining = 16384;
  for (std::size_t i = 0; i < effects.size(); ++i) {
    const auto& effect = effects[i];
    if (!effect->trees() || (effect->trees()->complete && !refresh && copies.empty())) {
      continue;
    }
    CopyHistoryTree draft(*effect->trees()->before);
    for (std::size_t j = i + 1; j < effects.size(); ++j) {
      const auto& child = effects[j];
      const auto path = pathBelow(effect->destination(), child->destination());
      checkReplay(token);
      if (!path) {
        if (pathBelow(child->destination(), effect->destination())) {
          break; // A later replacement carries this version into retained storage.
        }
        continue;
      }
      if (path->empty() && child->previous()) {
        break;
      }
      if (path->empty() || child->retained() || child->reversed()) {
        throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.move-undo.ancestor-no-history"));
      }
      const transfer::Tree leaf{.name = "item", .metadata = child->revision(), .children = {}};
      if (S_ISDIR(child->revision().st_mode) && !child->trees()) {
        throwFileError(FileErrorKind::Changed, i18n::tr("transfer.move-undo.overlap-no-proof"));
      }
      // Physical predecessors validate in whole-action preflight, including retained-parent bindings.
      draft.replace(
          *path, child->trees() ? *child->trees()->before : leaf,
          child->previous() ? child->previous()->tree().get() : nullptr, *effect->revisions(), token
      );
    }
    for (const auto& copied : copies) {
      checkReplay(token);
      const auto path = pathBelow(effect->destination(), copied->destination());
      if (!path) {
        continue;
      }
      if (path->empty()) {
        throwFileError(FileErrorKind::Unsupported, i18n::tr("transfer.move-undo.mixed-parent"));
      }
      draft.replace(
          *path, *copied->tree(), copied->previous() ? copied->previous()->tree().get() : nullptr, *effect->revisions(),
          token
      );
    }
    auto trees = std::make_shared<MoveTrees>(*effect->trees());
    trees->changed = draft.changedFolders();
    const auto folder = directory(effect->item());
    trees->after = std::make_shared<const transfer::Tree>(
        draft.finish(folder.get(), ".", *effect->revisions(), token, &remaining)
    );
    trees->complete = true;
    result[i] = effect->withTrees(std::move(trees));
  }
  return result;
}

bool luciole::move_sequence::needed(const Effects& effects, const CancelToken& token) {
  for (std::size_t i = 0; i < effects.size(); ++i) {
    check(token);
    const auto& effect = effects[i];
    if (effect->reversed() || !effect->previous() || !S_ISDIR(effect->previous()->tree()->metadata.st_mode)) {
      continue;
    }
    for (std::size_t j = 0; j < i; ++j) {
      if (const auto path = pathBelow(effect->destination(), effects[j]->destination()); path && !path->empty()) {
        return true;
      }
    }
  }
  return false;
}

luciole::move_sequence::Effects luciole::move_sequence::checkpoint(
    const Effects& effects, const Location& destination, std::size_t& remaining, const CancelToken& token,
    const std::vector<std::shared_ptr<const MoveFolder>>& folders
) {
  const bool affected = std::ranges::any_of(effects, [&](const auto& effect) {
    const auto path = pathBelow(destination, effect->destination());
    return path && !path->empty();
  });
  if (!affected) {
    return effects;
  }
  MoveParents folderParents;
  for (const auto& folder : folders) {
    folder->addTo(folderParents);
  }
  auto result = effects;
  for (auto& effect : result) {
    const auto path = pathBelow(destination, effect->destination());
    if (!path || effect->trees() || !S_ISDIR(effect->revision().st_mode)) {
      continue;
    }
    const auto bindings = sequenceParents(effects, *effect, folderParents, token);
    const auto retained = std::ranges::find_if(effects, [&](const auto& other) {
      return other->previous() && sameIdentity(statFd(other->previous()->item()), statFd(effect->item()));
    });
    if (retained != effects.end()) {
      (*retained)->previous()->validate(token, bindings);
      auto trees = std::make_shared<MoveTrees>();
      trees->before = trees->after = (*retained)->previous()->tree();
      effect = effect->withTrees(std::move(trees));
    } else {
      effect = effect->captureContents(remaining, token, bindings);
    }
  }
  return compose(result, true, token);
}

luciole::move_sequence::Effects luciole::move_sequence::prepare(const Effects& effects, const CancelToken& token) {
  auto result = compose(effects, true, token);
  std::size_t remaining = 16384;
  for (std::size_t i = 0; i < result.size(); ++i) {
    check(token);
    const auto& effect = result[i];
    if (!effect->previous() || !S_ISDIR(effect->previous()->tree()->metadata.st_mode)) {
      continue;
    }
    CopyHistoryTree draft(*effect->previous()->tree());
    for (std::size_t j = i; j > 0; --j) {
      check(token);
      const auto& earlier = result[j - 1];
      if (pathBelow(earlier->destination(), effect->destination())) {
        break; // This version arrived with that earlier ancestor, not with the job's initial destination.
      }
      const auto path = pathBelow(effect->destination(), earlier->destination());
      if (!path || path->empty()) {
        continue;
      }
      const transfer::Tree leaf{.name = "item", .metadata = earlier->revision(), .children = {}};
      if (S_ISDIR(earlier->revision().st_mode) && !earlier->trees()) {
        throwFileError(FileErrorKind::Changed, i18n::tr("transfer.move-sequence.no-ancestor-proof"));
      }
      draft.rewind(
          *path, earlier->trees() ? *earlier->trees()->before : leaf,
          earlier->previous() ? earlier->previous()->tree().get() : nullptr, *effect->revisions(), token
      );
    }
    countTree(draft.tree(), remaining, token);
    auto trees = std::make_shared<MoveTrees>();
    trees->before = std::make_shared<const transfer::Tree>(draft.tree());
    trees->after = effect->previous()->tree();
    trees->changed = draft.changedFolders();
    trees->complete = true;
    result[i] = effect->withPreviousTrees(std::move(trees));
  }
  return result;
}

std::shared_ptr<const luciole::MoveEffect> luciole::move_sequence::replayed(
    const std::shared_ptr<const MoveEffect>& effect, HistoryRevisions& revisions, const CancelToken& token
) {
  return effect->previous() ? effect->withPrevious(displacedVersion(*effect, false, revisions, token, {})) : effect;
}

void luciole::move_sequence::validate(
    const Effects& effects, const MoveParents& folderParents, bool undone, HistoryRevisions& revisions,
    const CancelToken& token
) {
  std::set<HistoryRevisions::Key> incoming;
  std::map<HistoryRevisions::Key, std::shared_ptr<const CopyEffect>> hidden;
  for (const auto& effect : effects) {
    const auto stamp = statFd(effect->item());
    incoming.emplace(stamp.st_dev, stamp.st_ino);
    if (effect->previous() && effect->previous()->hidden()) {
      const auto previous = statFd(effect->previous()->item());
      hidden[{previous.st_dev, previous.st_ino}] = effect->previous();
    }
  }
  for (const auto& effect : effects) {
    check(token);
    const auto bindings = sequenceParents(effects, *effect, folderParents, token);
    const auto stamp = statFd(effect->item());
    const auto retained = hidden.find({stamp.st_dev, stamp.st_ino});
    if (retained != hidden.end()) {
      retained->second->validate(token, bindings);
      if (effect->trees()) {
        CopyHistoryTree proof(*effect->trees()->after, effect->trees()->changed);
        auto fd = directory(effect->item());
        (void)proof.finish(fd.get(), ".", revisions, token);
      } else {
        revisions.validate(effect->revision(), stamp);
      }
    } else {
      effect->withPrevious({})->validate(effect->revision(), bindings, false, token);
    }
    if (effect->previous()) {
      const auto previous = statFd(effect->previous()->item());
      if (!incoming.contains({previous.st_dev, previous.st_ino})) {
        (void)displacedVersion(*effect, undone, revisions, token, bindings);
      }
    }
    if (!effect->reversed() || !effect->previous()) {
      effect->requireVacant(bindings);
    }
  }
}
