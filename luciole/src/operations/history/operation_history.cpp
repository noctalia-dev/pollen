#include "operations/history/operation_history.h"

#include "fs/background_job.h"
#include "fs/gio_interop.h"
#include "fs/posix_fd.h"
#include "i18n/i18n.h"
#include "operations/creation_stage.h"
#include "operations/history/copy_receipt.h"
#include "operations/history/history_mount.h"
#include "operations/history/history_revisions.h"
#include "operations/history/move_receipt.h"
#include "operations/history/output_proof.h"
#include "operations/history/owned_outputs.h"
#include "operations/history/parent_bindings.h"
#include "operations/history/provider_copy_proof.h"
#include "operations/history/removed_folder_facts.h"
#include "operations/transfer/transfer_staging.h"

#include <algorithm>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <ranges>
#include <thread>
#include <variant>

namespace {
  using namespace luciole;
  namespace ph = provider_history;
  std::atomic<unsigned> pendingCleanup{0};

  std::string relative(const Location& child, const Location& parent) {
    std::vector<std::string> names;
    auto current = child;
    while (current != parent) {
      if (names.size() == 64 || !current.parent() || !current.basename()) {
        throwFileError(FileErrorKind::Unsupported, i18n::tr("jobs.history.too-deep"));
      }
      names.push_back(*current.basename());
      current = *current.parent();
    }
    std::string result;
    for (const auto& name : std::views::reverse(names)) {
      if (!result.empty()) {
        result += '/';
      }
      result += name;
    }
    return result;
  }
  Location relocated(const Location& value, const Location& from, const Location& to) {
    return value == from ? to : to.resolve(relative(value, from));
  }

  enum class EventKind { Transfer, RemovedDirectory, CreatedDirectory };
  struct Event {
    EventKind kind;
    Location source, destination;
    bool directory = false;
    unsigned mode = 0700;
    std::shared_ptr<const RemovedFolderFacts> metadata;
  };
  void vacant(const Location& location, const CancelToken& token) {
    if (ph::info(location, token, true)) {
      throwFileError(FileErrorKind::Exists, i18n::tr("jobs.history.destination-occupied", "path", location.uri()));
    }
  }
  bool complete(const TransferResult& result) {
    return !result.error
        && (result.outcome == TransferOutcome::Copied
            || result.outcome == TransferOutcome::Moved
            || result.outcome == TransferOutcome::Linked
            || result.outcome == TransferOutcome::Skipped)
        && std::ranges::all_of(result.children, complete);
  }
} // namespace

struct luciole::OperationHistory::Publication {
  Location source, destination;
  OutputProof proof;
  std::size_t nativeEntries = 0;
};

struct luciole::OperationHistory::State {
  TransferAction action;
  CancelToken token;
  bool collecting = true, undone = false;
  std::vector<Event> events;
  std::map<std::string, unsigned> mergeModes;
  std::map<std::string, std::shared_ptr<const RemovedFolderFacts>> mergeMetadata;
  std::vector<std::pair<Location, Location>> movedFolders;
  std::vector<Location> copyTargets;
  std::map<std::string, std::pair<Location, Location>> pendingSources;
  std::shared_ptr<HistoryRevisions> revisions;
  OwnedOutputs outputs;
  ParentBindings bindings;
  ph::Budget budget;
  std::mutex mutex;
  std::uint64_t generation = 0;

  State(TransferAction value, CancelToken cancel, std::shared_ptr<HistoryRevisions> known)
      : action(value), token(std::move(cancel)), revisions(std::move(known)), outputs(token, revisions) {}
  void disable() {
    collecting = false;
    events.clear();
    outputs.clear();
    bindings.clear();
  }
  Location physical(Location location) const {
    for (const auto& [from, to] : movedFolders) {
      if (atOrBelow(location, from)) {
        location = relocated(location, from, to);
      }
    }
    return location;
  }
  void validateAll(const CancelToken& cancel) const;
  void finish();
  void restoreContainer(const Location& location, const Event& event);
  struct Reply {
    std::vector<TransferResult> results;
    std::shared_ptr<State> inverse;
    bool retire = false;
  };
  Reply reverse(const CancelToken& cancel, std::atomic<std::size_t>& completed, std::uint64_t version);
};

luciole::OperationHistory::OperationHistory(
    TransferAction action, CancelToken token, std::shared_ptr<HistoryRevisions> revisions
) {
  if (!revisions) {
    revisions = std::make_shared<HistoryRevisions>();
  }
  auto state = std::make_unique<State>(action, std::move(token), std::move(revisions));
  m_state = std::shared_ptr<State>(state.release(), [worker = std::this_thread::get_id()](State* retired) {
    auto owned = std::unique_ptr<State>(retired);
    if (worker == std::this_thread::get_id()) {
      return;
    }
    ++pendingCleanup;
    detail::runInThread([owned = std::move(owned)] mutable { owned.reset(); }, [] { --pendingCleanup; });
  });
}
luciole::OperationHistory::~OperationHistory() = default;
bool luciole::OperationHistory::cleanupPending() { return pendingCleanup != 0; }
bool luciole::OperationHistory::owns(const Location& destination) const {
  return m_state->outputs.owner(destination) != nullptr;
}

std::vector<luciole::TransferResult>
luciole::OperationHistory::replayLink(const Location& source, const Location& destination) {
  TransferResult result{source, TransferOutcome::Failed};
  bool placed = false;
  try {
    const auto literal = transferLinkTarget(source, destination);
    if (!literal) {
      throwFileError(FileErrorKind::Unsupported, i18n::tr("jobs.history.namespace-unavailable"));
    }
    ph::check(m_state->token);
    beforeTransfer(source, destination);
    m_state->bindings.bind(*destination.parent(), m_state->token);
    m_state->bindings.validate(m_state->token);
    if (destination.isNative()) {
      const auto parent =
          checkedFd(::open(destination.parent()->nativePath()->c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
      CreationStage stage(parent.get());
      if (::symlinkat(literal->c_str(), stage.fd(), "item") != 0) {
        throwErrno(errno);
      }
      stage.adopt(checkedFd(::openat(stage.fd(), "item", O_PATH | O_NOFOLLOW | O_CLOEXEC)));
      const auto publication = prepareNative(source, destination, stage.fd(), "item");
      ph::check(m_state->token);
      stage.publish(*destination.basename());
      placed = true;
      published(publication);
      if (!stage.clear()) {
        throwFileError(FileErrorKind::Other, i18n::tr("jobs.history.symlink-staging"));
      }
    } else {
      GError* error = nullptr;
      if (!g_file_make_symbolic_link(
              gioFile(destination).get(), literal->c_str(), gioCancellable(m_state->token), &error
          )) {
        const GErrorPtr owned(error);
        throw FileErrorException(fileError(*owned));
      }
      placed = true;
      const auto info = ph::info(destination, m_state->token);
      if (!readIsSymlink(info.get()) || g_strcmp0(g_file_info_get_symlink_target(info.get()), literal->c_str()) != 0) {
        throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.symlink-changed"));
      }
      published(prepareProvider(source, destination, destination));
    }
    result.outcome = TransferOutcome::Linked;
    result.destination = destination;
  } catch (const std::exception&) {
    result.error = currentFileError();
    result.outcome = placed                              ? TransferOutcome::Partial
        : result.error->kind == FileErrorKind::Cancelled ? TransferOutcome::Cancelled
                                                         : TransferOutcome::Failed;
    if (placed) {
      result.destination = destination;
    }
  }
  return {std::move(result)};
}

std::shared_ptr<luciole::OperationHistory::Publication> luciole::OperationHistory::prepareNative(
    const Location& source, const Location& destination, int parent, const std::string& name, bool recursive
) {
  if (!m_state->collecting) {
    return {};
  }
  try {
    if (m_state->action == TransferAction::Move) {
      m_state->bindings.bind(*source.parent(), m_state->token);
    }
    m_state->bindings.bind(*destination.parent(), m_state->token);
    // A conflict can discard this staging proof. Charge only the published tree.
    auto remaining = m_state->budget.entries;
    auto proof = OutputProof::capture(parent, name, remaining, m_state->token, recursive);
    // Keep revision facts without holding an open descriptor to the file payload.
    proof.remember(*m_state->revisions);
    return std::make_shared<Publication>(
        Publication{source, destination, std::move(proof), m_state->budget.entries - remaining}
    );
  } catch (const FileErrorException&) {
    m_state->disable();
    return {};
  }
}

std::shared_ptr<luciole::OperationHistory::Publication> luciole::OperationHistory::prepareProvider(
    const Location& source, const Location& destination, const Location& staged
) {
  if (!m_state->collecting) {
    return {};
  }
  try {
    if (m_state->action == TransferAction::Move) {
      m_state->bindings.bind(*source.parent(), m_state->token);
    }
    m_state->bindings.bind(*destination.parent(), m_state->token);
    OutputProof proof;
    if (destination.isNative()) {
      const auto parent = checkedFd(::open(staged.parent()->nativePath()->c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
      proof = OutputProof::capture(parent.get(), *staged.basename(), m_state->budget.entries, m_state->token);
      proof.remember(*m_state->revisions);
    } else {
      proof = OutputProof::capture(staged, m_state->budget, m_state->token);
    }
    return std::make_shared<Publication>(Publication{source, destination, std::move(proof)});
  } catch (const FileErrorException&) {
    m_state->disable();
    return {};
  }
}

void luciole::OperationHistory::published(
    const std::shared_ptr<Publication>& publication, bool exchanged, const MatchesPublication& matches
) {
  if (!publication || !m_state->collecting) {
    return;
  }
  try {
    if (publication->nativeEntries > m_state->budget.entries) {
      m_state->disable();
      return;
    }
    m_state->budget.entries -= publication->nativeEntries;
    auto proof = publication->proof;
    proof.name = *publication->destination.basename();
    if (auto* native = std::get_if<struct stat>(&proof.facts)) {
      auto parent =
          checkedFd(::open(publication->destination.parent()->nativePath()->c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
      const auto current = transfer::info(parent.get(), proof.name);
      if (S_ISDIR(native->st_mode)) {
        if (!sameRenamedRevision(*native, current, exchanged)) {
          throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.published-changed"));
        }
      } else {
        m_state->revisions->renamed(*native, current, exchanged);
      }
      *native = current;
    }
    proof.verify(publication->destination, m_state->token, *m_state->revisions, matches);
    if (m_state->action == TransferAction::Move) {
      const auto original = m_state->physical(publication->source);
      if (m_state->outputs.proofAt(publication->destination)
          || std::ranges::any_of(m_state->outputs.items(), [&](const auto& item) {
               return atOrBelow(item.location, publication->destination);
             })) {
        // A new move cannot overwrite an earlier moved source version and still restore every source.
        m_state->disable();
        return;
      }
      if (ph::info(original, m_state->token, true)) {
        m_state->pendingSources.insert_or_assign(
            publication->source.uri(), std::pair{original, publication->destination}
        );
      } else {
        m_state->outputs.edit(original, std::nullopt);
        if (proof.directory()) {
          m_state->movedFolders.emplace_back(original, publication->destination);
        }
      }
    }
    const bool directory = proof.directory();
    m_state->outputs.edit(publication->destination, std::move(proof));
    if (m_state->action != TransferAction::Move) {
      // Replacing a copied parent also discards the effects previously published below that name.
      std::erase_if(m_state->events, [&](const auto& event) {
        return atOrBelow(event.destination, publication->destination);
      });
    }
    m_state->events.push_back(
        {EventKind::Transfer, publication->source, publication->destination, directory, 0700, {}}
    );
    if (m_state->events.size() > 4096) {
      m_state->disable();
    }
  } catch (const FileErrorException&) {
    m_state->disable();
  }
}

void luciole::OperationHistory::beforeTransfer(const Location& source, const Location& destination) {
  if (!m_state->collecting) {
    return;
  }
  try {
    m_state->outputs.refreshEdited();
    if (m_state->action == TransferAction::Move && !transferLinkTarget(source, destination)) {
      m_state->disable();
      return;
    }
    m_state->outputs.checkOwner(destination, m_state->budget.entries);
    if (m_state->action == TransferAction::Move) {
      m_state->outputs.checkOwner(m_state->physical(source), m_state->budget.entries);
    }
  } catch (const FileErrorException&) {
    m_state->disable();
  }
}

void luciole::OperationHistory::observed(const struct stat& value, bool removed) {
  if (!m_state->collecting) {
    return;
  }
  try {
    m_state->revisions->observed(value, removed);
  } catch (const FileErrorException&) {
    m_state->disable();
  }
}

void luciole::OperationHistory::sourceRemoved(const Location& source) {
  if (!m_state->collecting) {
    return;
  }
  const auto found = m_state->pendingSources.find(source.uri());
  if (found == m_state->pendingSources.end()) {
    return;
  }
  try {
    const auto [original, destination] = found->second;
    const auto* output = m_state->outputs.owner(destination);
    const bool directory = output && output->location == destination && output->proof.directory();
    m_state->outputs.edit(original, std::nullopt);
    if (directory) {
      m_state->movedFolders.emplace_back(original, destination);
    }
    m_state->pendingSources.erase(found);
  } catch (const FileErrorException&) {
    m_state->disable();
  }
}

void luciole::OperationHistory::beforeMerge(const Location& source) {
  if (!m_state->collecting || m_state->action != TransferAction::Move) {
    return;
  }
  try {
    const auto value = ph::info(source, m_state->token);
    const auto mode = g_file_info_has_attribute(value.get(), G_FILE_ATTRIBUTE_UNIX_MODE)
        ? g_file_info_get_attribute_uint32(value.get(), G_FILE_ATTRIBUTE_UNIX_MODE) & 07777U
        : 0700U;
    m_state->mergeModes.emplace(source.uri(), mode);
    m_state->mergeMetadata.emplace(source.uri(), RemovedFolderFacts::capture(source));
    m_state->bindings.bind(*source.parent(), m_state->token);
  } catch (const FileErrorException&) {
    m_state->disable();
  }
}
void luciole::OperationHistory::removedMerge(const Location& source) {
  if (!m_state->collecting || m_state->action != TransferAction::Move) {
    return;
  }
  const auto mode = m_state->mergeModes.find(source.uri());
  if (mode == m_state->mergeModes.end()) {
    m_state->disable();
    return;
  }
  try {
    m_state->outputs.edit(m_state->physical(source), std::nullopt);
    m_state->events.push_back(
        {EventKind::RemovedDirectory, source, source, true, mode->second, m_state->mergeMetadata.at(source.uri())}
    );
  } catch (const FileErrorException&) {
    m_state->disable();
  }
}

void luciole::OperationHistory::State::validateAll(const CancelToken& cancel) const {
  bindings.validate(cancel);
  outputs.verify(cancel);
}

void luciole::OperationHistory::State::finish() {
  if (!pendingSources.empty()) {
    throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.sources-unconfirmed"));
  }
  outputs.refreshEdited();
  bindings.releaseIf([&](const Location& folder) {
    return std::ranges::any_of(events, [&](const auto& event) {
      return event.directory
          && ((action == TransferAction::Move && atOrBelow(folder, event.source))
              || (event.kind != EventKind::RemovedDirectory && atOrBelow(folder, event.destination)));
    });
  });
  validateAll(token);
  if (action != TransferAction::Move && !undone) {
    copyTargets.clear();
    for (const auto& item : outputs.items()) {
      copyTargets.push_back(item.location);
    }
  }
}

namespace luciole {
  class OperationCopyHistory final : public CopyReceipt {
  public:
    explicit OperationCopyHistory(std::shared_ptr<OperationHistory::State> state)
        : CopyReceipt(state->action), m_state(std::move(state)), m_generation(m_state->generation) {}
    CopyReplayResult reverse(const CancelToken& token, std::atomic<std::size_t>& completed) const override {
      auto reply = m_state->reverse(token, completed, m_generation);
      return {
          std::move(reply.results), reply.inverse ? std::make_shared<OperationCopyHistory>(reply.inverse) : nullptr,
          reply.retire
      };
    }
    std::vector<TransferResult> unconfirmed(const FileError& error) const override {
      std::vector<TransferResult> result;
      for (const auto& event : m_state->events) {
        result.emplace_back(event.destination, TransferOutcome::Failed, error);
      }
      return result;
    }
    std::size_t size() const override { return m_state->events.size(); }
    bool usesMount(const HistoryMount& mount) const override {
      return m_state->bindings.usesMount(mount) || std::ranges::any_of(m_state->events, [&](const auto& event) {
               return mount.contains(event.destination)
                   || (m_state->undone && m_state->action == TransferAction::Copy && mount.contains(event.source));
             });
    }

  private:
    std::shared_ptr<OperationHistory::State> m_state;
    std::uint64_t m_generation;
  };

  class OperationMoveHistory final : public MoveReceipt {
  public:
    explicit OperationMoveHistory(std::shared_ptr<OperationHistory::State> state)
        : m_state(std::move(state)), m_generation(m_state->generation) {}
    MoveReplayResult reverse(const CancelToken& token, std::atomic<std::size_t>& completed) const override {
      auto reply = m_state->reverse(token, completed, m_generation);
      return {
          std::move(reply.results), reply.inverse ? std::make_shared<OperationMoveHistory>(reply.inverse) : nullptr,
          reply.retire
      };
    }
    std::vector<TransferResult> unconfirmed(const FileError& error) const override {
      std::vector<TransferResult> result;
      for (const auto& event : m_state->events) {
        result.emplace_back(event.destination, TransferOutcome::Failed, error);
      }
      return result;
    }
    std::size_t size() const override { return m_state->events.size(); }
    bool usesMount(const HistoryMount& mount) const override {
      return m_state->bindings.usesMount(mount) || std::ranges::any_of(m_state->events, [&](const auto& event) {
               return mount.contains(event.source) || mount.contains(event.destination);
             });
    }

  private:
    std::shared_ptr<OperationHistory::State> m_state;
    std::uint64_t m_generation;
  };
} // namespace luciole

void luciole::OperationHistory::capture(
    const std::vector<TransferResult>& results, std::shared_ptr<const CopyReceipt>& copy,
    std::shared_ptr<const MoveReceipt>& move
) {
  if (!m_state->collecting || m_state->events.empty() || !std::ranges::all_of(results, complete)) {
    return;
  }
  try {
    m_state->finish();
    if (m_state->action == TransferAction::Move) {
      move = std::make_shared<OperationMoveHistory>(m_state);
    } else {
      copy = std::make_shared<OperationCopyHistory>(m_state);
    }
  } catch (const FileErrorException&) {
    m_state->disable();
  }
}

namespace {
  void setDirectoryMode(const Location& location, unsigned mode, const CancelToken& token) {
    if (location.isNative()) {
      const auto fd =
          checkedFd(::open(location.nativePath()->c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
      if (::fchmod(fd.get(), mode) != 0) {
        throwErrno(errno);
      }
    } else {
      GError* error = nullptr;
      if (!g_file_set_attribute_uint32(
              gioFile(location).get(), G_FILE_ATTRIBUTE_UNIX_MODE, mode, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
              gioCancellable(token), &error
          )) {
        const GErrorPtr owned(error);
        throw FileErrorException(fileError(*owned));
      }
    }
  }
  bool exists(const Location& location, const CancelToken& token) { return ph::info(location, token, true) != nullptr; }
} // namespace

void luciole::OperationHistory::State::restoreContainer(const Location& location, const Event& event) {
  outputs.refreshEdited();
  outputs.checkOwner(location, budget.entries);
  auto* proof = outputs.proofAt(location);
  if (!proof) {
    throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.source-proof-lost"));
  }
  if (event.metadata) {
    event.metadata->restore(location, std::get<struct stat>(proof->facts));
  } else {
    setDirectoryMode(location, event.mode, token);
  }
  if (auto* native = std::get_if<struct stat>(&proof->facts)) {
    struct stat current{};
    if (::lstat(location.nativePath()->c_str(), &current) != 0) {
      throwErrno(errno);
    }
    if (!sameIdentity(*native, current)) {
      throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.source-replaced"));
    }
    *native = current;
  } else {
    auto& facts = std::get<ph::Tree>(proof->facts);
    if (facts.attributes.contains(G_FILE_ATTRIBUTE_UNIX_MODE)) {
      const auto current = ph::info(location, token);
      const luciole::GString text(g_file_info_get_attribute_as_string(current.get(), G_FILE_ATTRIBUTE_UNIX_MODE));
      facts.attributes[G_FILE_ATTRIBUTE_UNIX_MODE] = text.get();
    }
    proof->refreshFolder(location, token);
  }
}

luciole::OperationHistory::State::Reply luciole::OperationHistory::State::reverse(
    const CancelToken& cancel, std::atomic<std::size_t>& completed, std::uint64_t version
) {
  const std::unique_lock guard(mutex);
  Reply reply;
  bool applied = false;
  std::optional<Location> active;
  bool incompleteEffect = false;
  const bool copyUndo = action != TransferAction::Move && !undone;
  const bool copyRedo = action != TransferAction::Move && undone;
  try {
    ph::check(cancel);
    if (version != generation) {
      throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.stale"));
    }
    validateAll(cancel);
    OperationHistory next(action, cancel, revisions);
    next.m_state->bindings = bindings.duplicate();
    std::atomic<std::uint64_t> bytes{0};
    if (copyUndo) {
      for (const auto& item : std::views::reverse(outputs.items())) {
        active = item.location;
        incompleteEffect = false;
        bindings.validate(cancel);
        item.proof.verify(item.location, cancel, *revisions);
        reply.results.emplace_back(item.location, TransferOutcome::Failed);
        // Recursive deletion may complete some children before a later error or cancellation.
        applied = true;
        incompleteEffect = true;
        item.proof.remove(item.location, cancel, revisions);
        reply.results.back().outcome = TransferOutcome::Deleted;
        incompleteEffect = false;
        completed.fetch_add(1);
      }
      next.m_state->events = events;
      next.m_state->copyTargets = copyTargets;
      next.m_state->undone = true;
    } else if (copyRedo) {
      for (const auto& target : copyTargets) {
        vacant(target, cancel);
      }
      // Check every external source before publishing any replayed copy. Current source contents are read
      // by the ordinary transfer; history does not retain the previous bytes or require their old revision.
      for (std::size_t i = 0; i < events.size(); ++i) {
        const auto& event = events[i];
        const bool producedEarlier =
            std::any_of(events.begin(), events.begin() + static_cast<std::ptrdiff_t>(i), [&](const auto& earlier) {
              return earlier.directory && atOrBelow(event.source, earlier.destination);
            });
        if (!producedEarlier && action != TransferAction::Link) {
          (void)ph::info(event.source, cancel);
        }
      }
      for (const auto& event : events) {
        active = event.source;
        ph::check(cancel);
        auto results = runHistoryTransfer(event.source, event.destination, action, next, cancel, bytes);
        applied |= std::ranges::any_of(results, [](const auto& result) {
          return result.outcome != TransferOutcome::Failed
              && result.outcome != TransferOutcome::Cancelled
              && result.outcome != TransferOutcome::Skipped;
        });
        reply.results.insert(reply.results.end(), results.begin(), results.end());
        if (!std::ranges::all_of(results, complete)) {
          throw FileErrorException(
              results.front().error.value_or(FileError{FileErrorKind::Other, i18n::tr("jobs.history.copy-incomplete")})
          );
        }
        completed.fetch_add(1);
      }
      if (!next.m_state->collecting) {
        throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.copies-unverified"));
      }
      next.m_state->finish();
    } else {
      struct Task {
        Event event;
        Location from, to;
        bool done = false;
      };
      std::vector<Task> tasks;
      for (const auto& event : std::views::reverse(events)) {
        tasks.push_back({event, physical(event.destination), event.source});
      }
      // All occupied return names must belong to another recorded item that will move away first.
      for (const auto& task : tasks) {
        if (task.event.kind != EventKind::CreatedDirectory && exists(task.to, cancel)) {
          const bool vacated = std::ranges::any_of(tasks, [&](const auto& other) {
            return other.event.kind == EventKind::Transfer && atOrBelow(task.to, other.from);
          });
          if (!vacated) {
            throwFileError(FileErrorKind::Exists, i18n::tr("jobs.history.return-occupied", "path", task.to.uri()));
          }
        }
      }
      next.m_state->outputs.assign(outputs.items());
      std::vector<std::pair<Location, Event>> created;
      std::size_t remaining = tasks.size();
      while (remaining) {
        bool progressed = false;
        for (auto& task : tasks) {
          if (task.done) {
            continue;
          }
          ph::check(cancel);
          active = task.from;
          incompleteEffect = false;
          next.m_state->outputs.refreshEdited();
          if (task.event.kind == EventKind::CreatedDirectory) {
            const auto* proof = next.m_state->outputs.proofAt(task.from);
            if (!proof || !proof->children.empty()) {
              continue;
            }
            next.beforeMerge(task.from);
            next.m_state->outputs.checkOwner(task.from, next.m_state->budget.entries);
            applied = true;
            incompleteEffect = true;
            proof->remove(task.from, cancel, revisions);
            next.removedMerge(task.from);
            reply.results.emplace_back(task.from, TransferOutcome::Moved);
            incompleteEffect = false;
          } else {
            if (!exists(*task.to.parent(), cancel) || exists(task.to, cancel)) {
              continue;
            }
            bindings.validate(cancel);
            if (task.event.kind == EventKind::RemovedDirectory) {
              next.m_state->bindings.bind(*task.to.parent(), cancel);
              ph::check(cancel);
              ph::createDirectory(task.to, cancel);
              applied = true;
              active = task.to;
              incompleteEffect = true;
              setDirectoryMode(task.to, 0700, cancel);
              OutputProof proof;
              if (task.to.isNative()) {
                const auto parent =
                    checkedFd(::open(task.to.parent()->nativePath()->c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
                proof = OutputProof::capture(parent.get(), *task.to.basename(), next.m_state->budget.entries, cancel);
              } else {
                proof = OutputProof::capture(task.to, next.m_state->budget, cancel);
              }
              next.m_state->outputs.edit(task.to, std::move(proof));
              next.m_state->events.push_back(
                  {EventKind::CreatedDirectory, task.to, task.to, true, task.event.mode, task.event.metadata}
              );
              created.emplace_back(task.to, task.event);
              reply.results.emplace_back(task.to, TransferOutcome::Moved);
              incompleteEffect = false;
            } else {
              next.m_state->outputs.checkOwner(task.from, next.m_state->budget.entries);
              auto results = runHistoryTransfer(task.from, task.to, TransferAction::Move, next, cancel, bytes);
              applied |= std::ranges::any_of(results, [](const auto& result) {
                return result.outcome == TransferOutcome::Moved || result.outcome == TransferOutcome::Partial;
              });
              reply.results.insert(reply.results.end(), results.begin(), results.end());
              if (!std::ranges::all_of(results, complete)) {
                throw FileErrorException(results.front().error.value_or(
                    FileError{FileErrorKind::Other, i18n::tr("jobs.history.move-incomplete")}
                ));
              }
              if (!next.m_state->collecting) {
                throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.no-inverse"));
              }
              if (task.event.directory) {
                for (auto& other : tasks) {
                  if (!other.done && &other != &task && atOrBelow(other.from, task.from)) {
                    other.from = relocated(other.from, task.from, task.to);
                  }
                }
              }
            }
          }
          task.done = progressed = true;
          --remaining;
          completed.fetch_add(1);
        }
        if (!progressed) {
          throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.move-conflicts"));
        }
      }
      for (const auto& [location, event] : std::views::reverse(created)) {
        active = location;
        incompleteEffect = true;
        next.m_state->restoreContainer(location, event);
        incompleteEffect = false;
      }
      next.m_state->finish();
    }
    ++generation;
    reply.inverse = next.m_state;
    return reply;
  } catch (const std::exception&) {
    const auto error = currentFileError();
    reply.retire = applied
        || error.kind == FileErrorKind::Changed
        || error.kind == FileErrorKind::NotDirectory
        || (!copyRedo && error.kind == FileErrorKind::Missing);
    if (reply.retire) {
      ++generation;
    } else {
      // A preflight failure consumes no operation. A newly constructed wrapper keeps the same generation.
      // The caller still owns this State through its current receipt.
    }
    const auto outcome = incompleteEffect        ? TransferOutcome::Partial
        : error.kind == FileErrorKind::Cancelled ? TransferOutcome::Cancelled
                                                 : TransferOutcome::Failed;
    if (reply.results.empty()) {
      for (const auto& event : events) {
        reply.results.emplace_back(undone ? event.source : event.destination, outcome, error);
      }
    } else if (reply.results.back().outcome == TransferOutcome::Failed) {
      reply.results.back().error = error;
      reply.results.back().outcome = outcome;
    } else if (!std::ranges::any_of(reply.results, [](const auto& result) { return result.error.has_value(); })) {
      reply.results.emplace_back(active.value_or(events.front().destination), outcome, error);
    }
    return reply;
  }
}
