#include "operations/transfer/transfer_service.h"

#include "fs/background_job.h"
#include "fs/cancel_token.h"
#include "fs/filename.h"
#include "fs/gio_interop.h"
#include "fs/posix_fd.h"
#include "fs/system_mounts.h"
#include "fs/transfer_types.h"
#include "i18n/i18n.h"
#include "operations/conflict_gate.h"
#include "operations/history/copy_receipt.h"
#include "operations/history/history_revisions.h"
#include "operations/history/move_receipt.h"
#include "operations/history/operation_history.h"
#include "operations/transfer/native_history.h"
#include "operations/transfer/native_transfer.h"
#include "operations/transfer/provider_transfer.h"
#include "operations/transfer/transfer_copy.h"
#include "operations/transfer/transfer_estimate.h"
#include "operations/transfer/transfer_meter.h"
#include "operations/transfer/transfer_rate.h"
#include "operations/transfer/transfer_staging.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <glib.h>
#include <map>
#include <span>
#include <sys/stat.h>
#include <utility>

namespace {
  using namespace luciole::transfer;

  // Provider history keeps its storage on network destinations. Phones cannot all move it between folders, and
  // application history verifies them by object identity instead.
  bool keepsProviderHistory(const luciole::TransferRequest& request) {
    return !request.destination.isNative() && !luciole::transferDeviceDestination(request.destination);
  }

  struct Job {
    explicit Job(luciole::TransferRequest transfer) : request(std::move(transfer)) {}
    luciole::TransferRequest request;
    // Items between native folders, or all of them through a provider when a location is not native.
    luciole::NativeTransfer native;
    std::unique_ptr<luciole::ProviderTransfer> provider;
    std::map<std::pair<dev_t, ino_t>, struct stat> changedLinks;
    std::size_t mergedItems = 0;
    std::vector<luciole::TransferResult> outcomes;
  };

  struct Answer {
    luciole::TransferConflictChoice choice;
    bool applyToAll = false;
  };
  using Gate = luciole::ConflictGate<luciole::TransferConflict, Answer>;

  struct Reply {
    std::vector<luciole::TransferResult> results;
    std::string report;
    std::shared_ptr<const luciole::MoveReceipt> receipt;
    std::shared_ptr<const luciole::CopyReceipt> copyReceipt;
  };

  std::string reportUri(const luciole::Location& location) {
    const std::unique_ptr<GUri, decltype(&g_uri_unref)> parsed(
        g_uri_parse(
            location.uri().c_str(), static_cast<GUriFlags>(G_URI_FLAGS_ENCODED | G_URI_FLAGS_HAS_PASSWORD), nullptr
        ),
        g_uri_unref
    );
    if (!parsed) {
      return i18n::tr("transfer.result.invalid-location");
    }
    const luciole::GString safe(g_uri_to_string_partial(parsed.get(), G_URI_HIDE_PASSWORD));
    return safe ? std::string(safe.get()) : i18n::tr("transfer.result.invalid-location");
  }

  std::string jobReport(const std::vector<luciole::TransferResult>& results) {
    std::string report = i18n::tr("transfer.result.title") + "\n";
    constexpr std::array labelKeys{"transfer.result.moved",  "transfer.result.copied", "common.skipped",
                                   "common.failed",          "common.cancelled",       "transfer.result.partial",
                                   "transfer.result.linked", "transfer.result.deleted"};
    std::function<void(const luciole::TransferResult&)> append = [&](const auto& result) {
      if (report.size() > 16 * 1024 * 1024) {
        return;
      }
      report += reportUri(result.source)
          + (result.destination ? " -> " + reportUri(*result.destination) : "")
          + "\n  "
          + i18n::tr(labelKeys.at(static_cast<std::size_t>(result.outcome)));
      report += result.retryable ? " " + i18n::tr("transfer.result.retry-available") : "";
      report += result.error ? "\n  " + result.error->message + "\n" : "\n";
      for (const auto& child : result.children) {
        append(child);
      }
    };
    for (const auto& result : results) {
      append(result);
    }
    if (report.size() > 16 * 1024 * 1024) {
      report += "\n" + i18n::tr("transfer.result.truncated") + "\n";
    }
    return report;
  }

} // namespace

struct luciole::TransferService::State {
  std::function<void()> changed;
  bool active = false;
  TransferAction action = TransferAction::Move;
  std::size_t total = 0;
  transfer::WritebackOps writeback;
  std::atomic<TransferFlush> flush{TransferFlush::None};
  std::optional<std::chrono::steady_clock::time_point> startedAt, finishedAt;
  std::atomic<std::uint64_t> bytes{0};
  TransferMeter meter;
  TransferRateMeter rate;
  CancelToken token;
  std::shared_ptr<transfer::PauseState> pause = std::make_shared<transfer::PauseState>();
  // True while a native, non-link run offers pause; provider, link and replay paths have no park points.
  bool pauseCapable = false;
  std::vector<TransferResult> results;
  Gate gate;
  std::uint64_t jobId = 0;
  std::shared_ptr<Job> job;
  std::size_t retryable = 0;
  std::string report;
  std::shared_ptr<const MoveReceipt> receipt;
  std::shared_ptr<const CopyReceipt> copyReceipt;
  bool historyRetired = false;
  bool operationHistory = false;

  // Clears the worker counters and the reader-side rate.
  void resetProgress(bool measuring) {
    meter.reset(measuring);
    rate.reset();
  }
  void beginTransfer(const TransferRequest& request, bool retry) {
    active = true;
    // Elapsed time covers the attempt being started now, so a retry measures the retry.
    startedAt = std::chrono::steady_clock::now();
    finishedAt.reset();
    action = request.action;
    total = request.sources.size();
    bytes.store(0);
    // Retries may revisit only failed children of a merged folder, links write no payload bytes, and
    // unsupported schemes skip measurement.
    resetProgress(
        !retry && request.action != TransferAction::Link && std::ranges::all_of(request.sources, measurableSource)
    );
    flush.store(TransferFlush::None);
    token = CancelToken{};
    // Each run starts unpaused, whatever the previous run left behind.
    pause = std::make_shared<transfer::PauseState>();
    pauseCapable = request.action != TransferAction::Link
        && request.destination.isNative()
        && std::ranges::all_of(request.sources, [](const auto& source) { return source.isNative(); });
    receipt.reset();
    copyReceipt.reset();
    historyRetired = false;
    if (!retry) {
      ++jobId;
      results.clear();
      report.clear();
      retryable = 0;
      job.reset();
    }
  }

  static void notify(const std::shared_ptr<State>& owner) {
    auto* source = g_idle_source_new();
    g_source_set_priority(source, G_PRIORITY_DEFAULT);
    g_source_set_callback(
        source,
        [](gpointer data) -> gboolean {
          const auto& retained = *static_cast<std::shared_ptr<State>*>(data);
          const auto callback = retained->changed;
          if (callback) {
            callback();
          }
          return G_SOURCE_REMOVE;
        },
        new std::shared_ptr<State>(owner), [](gpointer data) { delete static_cast<std::shared_ptr<State>*>(data); }
    );
    g_source_attach(source, nullptr);
    g_source_unref(source);
  }
};

namespace {
  // Worker side of a conflict: remembered policies first, then the gate.
  Work::Choose conflictAsker(
      Gate& gate, std::function<void()> published, luciole::CancelToken token, bool allowMerge,
      std::map<std::pair<mode_t, mode_t>, luciole::TransferConflictChoice>& policies
  ) {
    return [&gate, published = std::move(published), token = std::move(token), allowMerge, &policies](
               const Source& source, const luciole::Location& destination, const std::string& target,
               const struct stat& existing, bool forcePrompt
           ) {
      const auto kind = std::pair{source.metadata.st_mode & S_IFMT, existing.st_mode & S_IFMT};
      if (!forcePrompt) {
        if (const auto found = policies.find(kind); found != policies.end()) {
          return found->second;
        }
      }
      const bool folders = S_ISDIR(source.metadata.st_mode) && S_ISDIR(existing.st_mode);
      luciole::TransferConflict conflict{
          .id = 0,
          .source = source.location,
          .destination = destination.child(target),
          .name = luciole::filenameDisplayText(target),
          .sourceDirectory = S_ISDIR(source.metadata.st_mode),
          .destinationDirectory = S_ISDIR(existing.st_mode),
          .sourceSize = S_ISDIR(source.metadata.st_mode) || source.metadata.st_size < 0
              ? std::nullopt
              : std::optional<std::uint64_t>(source.metadata.st_size),
          .destinationSize = S_ISDIR(existing.st_mode) || existing.st_size < 0
              ? std::nullopt
              : std::optional<std::uint64_t>(existing.st_size),
          .sourceModified = source.metadata.st_mtim.tv_sec < 0
              ? std::nullopt
              : std::optional<std::uint64_t>(source.metadata.st_mtim.tv_sec),
          .destinationModified =
              existing.st_mtim.tv_sec < 0 ? std::nullopt : std::optional<std::uint64_t>(existing.st_mtim.tv_sec),
          .canMerge = allowMerge && folders,
          .canApplyToAll = allowMerge,
          .scopeLabel =
              folders ? i18n::tr("transfer.conflict.apply-all-folders") : i18n::tr("transfer.conflict.apply-all")
      };
      const auto answer = gate.ask(std::move(conflict), token, published);
      if (!answer) {
        return luciole::TransferConflictChoice::Cancel;
      }
      if (answer->applyToAll && answer->choice != luciole::TransferConflictChoice::Cancel) {
        policies.insert_or_assign(kind, answer->choice);
      }
      return answer->choice;
    };
  }
} // namespace

luciole::TransferService::TransferService() : m_state(std::make_shared<State>()) {}
void luciole::TransferService::useOperationHistory() {
  if (!busy() && !m_state->job) {
    m_state->operationHistory = true;
  }
}
luciole::TransferService::TransferService(transfer::WritebackOps ops) : TransferService() {
  m_state->writeback = std::move(ops);
}
luciole::TransferFlush luciole::TransferService::flushPhase() const { return m_state->flush.load(); }

std::optional<std::chrono::milliseconds> luciole::TransferService::elapsed() const {
  // A transfer loaded from history never ran here, so it has no measured duration.
  if (!m_state->startedAt || !m_state->finishedAt) {
    return {};
  }
  return std::chrono::duration_cast<std::chrono::milliseconds>(*m_state->finishedAt - *m_state->startedAt);
}
luciole::TransferService::~TransferService() {
  m_state->changed = {};
  shutdown();
}
void luciole::TransferService::setChangedCallback(std::function<void()> callback) {
  m_state->changed = std::move(callback);
}
bool luciole::TransferService::busy() const { return m_state->active; }
std::size_t luciole::TransferService::total() const { return m_state->total; }
std::size_t luciole::TransferService::completed() const { return m_state->meter.completed(); }
std::uint64_t luciole::TransferService::bytes() const { return m_state->bytes.load(); }
luciole::TransferProgress luciole::TransferService::progress() const {
  State& state = *m_state;
  TransferProgress out;
  out.bytes = state.bytes.load();
  out.total = state.total;
  state.meter.read(out);
  // Only a running job has a rate and stops at completion.
  if (state.active) {
    const auto reading = state.rate.sample(out.bytes);
    out.bytesPerSecond = reading.live;
    out.etaBytesPerSecond = reading.smoothed;
  }
  return out;
}
luciole::TransferAction luciole::TransferService::action() const { return m_state->action; }
const std::vector<luciole::TransferResult>& luciole::TransferService::results() const { return m_state->results; }
void luciole::TransferService::cancel() {
  // The terminal flush keeps the job active and cannot be cancelled once started.
  if (flushPhase() == TransferFlush::Final) {
    return;
  }
  shutdown();
}
bool luciole::TransferService::canPause() const {
  // Provider, link and replay paths have no pause checkpoints; a flush runs to its end once started.
  return m_state->active
      && m_state->pauseCapable
      && m_state->flush.load() == TransferFlush::None
      && !m_state->gate.pending();
}
void luciole::TransferService::pause() {
  if (canPause()) {
    m_state->pause->paused.store(true);
  }
}
void luciole::TransferService::resume() {
  if (m_state->pause->paused.exchange(false)) {
    luciole::transfer::wakePaused(m_state->pause);
  }
}
bool luciole::TransferService::paused() const { return m_state->active && m_state->pause->paused.load(); }
void luciole::TransferService::shutdown() {
  m_state->token.cancel();
  m_state->gate.wake();
  luciole::transfer::wakePaused(m_state->pause);
}
std::optional<luciole::TransferConflict> luciole::TransferService::conflict() const { return m_state->gate.pending(); }
bool luciole::TransferService::resolve(std::uint64_t id, TransferConflictChoice choice, bool applyToAll) {
  if (choice < TransferConflictChoice::Replace || choice > TransferConflictChoice::Merge) {
    return false;
  }
  const auto& token = m_state->token;
  return m_state->gate.resolve(id, Answer{.choice = choice, .applyToAll = applyToAll}, [&](const auto& conflict) {
    if ((choice == TransferConflictChoice::Merge && !conflict.canMerge)
        || (applyToAll && (!conflict.canApplyToAll || choice == TransferConflictChoice::Cancel))) {
      return false;
    }
    if (choice == TransferConflictChoice::Cancel) {
      token.cancel();
      luciole::transfer::wakePaused(m_state->pause);
    }
    return true;
  });
}

std::size_t luciole::TransferService::retryable() const { return busy() ? 0 : m_state->retryable; }
const std::string& luciole::TransferService::report() const { return m_state->report; }
std::uint64_t luciole::TransferService::jobId() const { return m_state->jobId; }
std::shared_ptr<const luciole::MoveReceipt> luciole::TransferService::receipt() const { return m_state->receipt; }
std::shared_ptr<const luciole::MoveReceipt> luciole::TransferService::takeReceipt() {
  return std::move(m_state->receipt);
}
bool luciole::TransferService::historyRetired() const { return m_state->historyRetired; }
std::shared_ptr<const luciole::CopyReceipt> luciole::TransferService::copyReceipt() const {
  return m_state->copyReceipt;
}
std::shared_ptr<const luciole::CopyReceipt> luciole::TransferService::takeCopyReceipt() {
  return std::move(m_state->copyReceipt);
}
bool luciole::TransferService::start(TransferRequest request) { return launch(std::move(request), false); }
bool luciole::TransferService::retryFailed() {
  return m_state->job && retryable() > 0 ? launch(m_state->job->request, true) : false;
}
namespace {
  using namespace luciole;
  bool sourcePendingRetry(const Job& job, std::size_t index) {
    if (job.provider) {
      return index >= job.outcomes.size() || job.provider->hasRetryableSource(index);
    }
    return job.native.hasRetryableSource(index);
  }

  std::vector<luciole::Location> guardSourcesFor(const Job& job, bool retry) {
    if (!retry) {
      return job.request.sources;
    }
    std::vector<luciole::Location> sources;
    for (std::size_t i = 0; i < job.request.sources.size(); ++i) {
      if (sourcePendingRetry(job, i)) {
        sources.push_back(job.request.sources[i]);
      }
    }
    return sources;
  }

  std::vector<luciole::Fd>
  openTransferMounts(const Job& job, bool retry, bool allowMerge, const luciole::CancelToken& token) {
    const auto pendingSources = guardSourcesFor(job, retry);
    auto mounts = luciole::openSystemMounts(pendingSources, token, false);
    if (auto destination = luciole::openSystemMount(job.request.destination, token, true); destination.valid()) {
      mounts.push_back(std::move(destination));
    }
    if (job.request.action == luciole::TransferAction::Link) {
      return mounts;
    }
    const auto append = [&](std::vector<luciole::Fd> opened) {
      for (auto& fd : opened) {
        mounts.push_back(std::move(fd));
      }
    };
    append(luciole::openSystemMountsInside(pendingSources, token));
    if (!job.request.destination.isNative()) {
      return mounts;
    }
    std::vector<luciole::Location> destinationChildren;
    std::vector<luciole::Location> mergeDirectories;
    destinationChildren.reserve(pendingSources.size());
    for (const auto& source : pendingSources) {
      if (const auto base = source.basename(); base && !base->empty()) {
        auto target = job.request.destination.child(*base);
        if (allowMerge) {
          if (const auto targetPath = target.nativePath()) {
            struct stat entry{};
            if (::lstat(targetPath->c_str(), &entry) == 0 && S_ISDIR(entry.st_mode)) {
              mergeDirectories.push_back(target);
            }
          }
        }
        destinationChildren.push_back(std::move(target));
      }
    }
    append(luciole::openSystemMounts(destinationChildren, token, false));
    if (!mergeDirectories.empty()) {
      append(luciole::openSystemMountsInside(mergeDirectories, token));
    }
    return mounts;
  }

  bool hasRetryableResult(const luciole::TransferResult& result) {
    return result.retryable || std::ranges::any_of(result.children, hasRetryableResult);
  }

  void updatePendingResult(
      luciole::TransferResult& result, luciole::TransferOutcome outcome, const luciole::FileError& error
  ) {
    if (result.outcome != luciole::TransferOutcome::Partial) {
      result.outcome = outcome;
    }
    result.error = error;
    for (auto& child : result.children) {
      if (hasRetryableResult(child)) {
        updatePendingResult(child, outcome, error);
      }
    }
  }

  std::vector<luciole::TransferResult> failedResults(Job& job, bool retry, const luciole::FileError& failure) {
    const bool cancelled = failure.kind == luciole::FileErrorKind::Cancelled;
    const auto outcome = cancelled ? luciole::TransferOutcome::Cancelled : luciole::TransferOutcome::Failed;
    const auto error = cancelled ? transferCancelledError() : failure;
    if (retry && job.outcomes.size() == job.request.sources.size()) {
      auto results = job.outcomes;
      for (std::size_t i = 0; i < results.size(); ++i) {
        if (sourcePendingRetry(job, i)) {
          updatePendingResult(results[i], outcome, error);
        }
      }
      job.outcomes = results;
      return results;
    }
    std::vector<luciole::TransferResult> results;
    results.reserve(job.request.sources.size());
    for (const auto& source : job.request.sources) {
      results.emplace_back(source, outcome, error);
    }
    return results;
  }
} // namespace

bool luciole::TransferService::launch(TransferRequest request, bool retry) {
  if (busy() || request.sources.empty()) {
    return false;
  }
  m_state->beginTransfer(request, retry);
  auto job = retry ? m_state->job : std::make_shared<Job>(std::move(request));
  runJob<Reply>(
      [owner = m_state, job, token = m_state->token, retry] {
        const bool allowMerge = job->request.allowMerge && job->request.action != TransferAction::Link;
        const auto mounts = openTransferMounts(*job, retry, allowMerge, token);
        std::map<std::pair<mode_t, mode_t>, TransferConflictChoice> policies;
        Work work{
            token, owner->bytes,
            conflictAsker(owner->gate, [owner] { State::notify(owner); }, token, allowMerge, policies)
        };
        work.writeback.ops = owner->writeback;
        work.pause = owner->pause;
        work.writeback.phase = [owner](TransferFlush phase) {
          if (owner->flush.exchange(phase) != phase) {
            State::notify(owner);
          }
        };
        work.allowMerge = allowMerge;
        // The copy threads report their own entries, so a folder copy counts files, not source roots.
        work.nameObserver = [owner](const std::string& name) {
          owner->meter.setCurrentName(filenameDisplayText(name));
        };
        work.fileObserver = [owner] { owner->meter.fileDone(); };
        auto revisions = std::make_shared<HistoryRevisions>();
        work.history = revisions;
        const bool administrator = job->request.destination.isAdmin()
            || std::ranges::any_of(job->request.sources, [](const auto& source) { return source.isAdmin(); });
        auto operationHistory = owner->operationHistory && !retry && !administrator
            ? std::make_unique<OperationHistory>(job->request.action, token, revisions)
            : nullptr;
        work.operationHistory = operationHistory.get();
        const auto& requested = job->request;
        const bool moving = requested.action == TransferAction::Move;
        const auto budget = !retry && !administrator ? transferHistoryBudget(moving ? 14 : 7) : 0;
        NativeCopyHistory copyHistory(
            !moving && requested.destination.isNative() ? budget : 0, token, revisions, requested.destination,
            requested.action
        );
        NativeMoveHistory moveHistory(moving ? budget : 0, token, revisions, requested.destination, requested.sources);
        moveHistory.attach(
            work,
            !retry
                && moving
                && requested.destination.isNative()
                && std::ranges::all_of(requested.sources, [](const auto& source) { return source.isNative(); })
        );
        copyHistory.attach(work);
        work.changedLinks = job->changedLinks;
        work.mergedItems = job->mergedItems;
        const bool remote = !job->request.destination.isNative()
            || std::ranges::any_of(job->request.sources, [](const auto& source) { return !source.isNative(); });
        if (remote && !job->provider) {
          job->provider = std::make_unique<ProviderTransfer>(job->request);
        }
        auto outcomes = remote
            ? job->provider->run(
                  token, owner->bytes, owner->meter.completed(),
                  [&](TransferConflict conflict) {
                    const auto answer = owner->gate.ask(std::move(conflict), token, [owner] { State::notify(owner); });
                    return answer ? answer->choice : TransferConflictChoice::Cancel;
                  },
                  &work, !retry && !administrator && keepsProviderHistory(job->request) && !operationHistory,
                  // Provider transfers offer no pause, so their scan has nothing to park on.
                  [owner, token](std::span<const Location> eligible) {
                    owner->meter.measure(eligible, token, nullptr, {}, true);
                  }
              )
            : retry ? job->native.retry(job->outcomes, requested.action, work, owner->meter)
                    : job->native.run(requested, work, owner->meter);
        owner->meter.stopEstimating();
        owner->meter.clearCurrentName();
        job->changedLinks = std::move(work.changedLinks);
        job->mergedItems = work.mergedItems;
        std::shared_ptr<const MoveReceipt> receipt;
        std::shared_ptr<const CopyReceipt> copyReceipt;
        const auto complete = [](auto&& self, const TransferResult& item) -> bool {
          return !item.error
              && (item.outcome == TransferOutcome::Moved
                  || item.outcome == TransferOutcome::Copied
                  || item.outcome == TransferOutcome::Linked
                  || item.outcome == TransferOutcome::Skipped)
              && std::ranges::all_of(item.children, [&](const auto& child) { return self(self, child); });
        };
        if (work.operationHistory
            && std::ranges::all_of(outcomes, [&](const auto& item) { return complete(complete, item); })) {
          work.operationHistory->capture(outcomes, copyReceipt, receipt);
          job->outcomes = outcomes;
          return Reply{
              .results = outcomes,
              .report = jobReport(outcomes),
              .receipt = std::move(receipt),
              .copyReceipt = std::move(copyReceipt)
          };
        }
        const auto moves = job->native.completedMoves(outcomes);
        if (!retry && !remote && moves) {
          receipt = moveHistory.capture(moves->items, moves->merged);
        }
        // Only a native Move leaves anything to preserve here, so a provider's receipt below never competes with it.
        if (!receipt && (moveHistory.captureFailed() || !moves)) {
          moveHistory.preserve(outcomes);
        }
        if (!receipt && !retry && job->provider) {
          receipt = job->provider->takeMoveReceipt(token);
        }
        const auto copied = job->provider ? job->provider->completedCopies() : job->native.completedCopies(outcomes);
        copyReceipt = copyHistory.capture(copied);
        if (!copyReceipt && !retry && job->provider) {
          copyReceipt = job->provider->takeCopyReceipt(token);
        }
        if (!copyReceipt && (copyHistory.captureFailed() || !copied)) {
          copyHistory.preserve(outcomes);
        }
        job->outcomes = outcomes;
        auto report = jobReport(outcomes);
        return Reply{
            .results = std::move(outcomes),
            .report = std::move(report),
            .receipt = std::move(receipt),
            .copyReceipt = std::move(copyReceipt)
        };
      },
      [owner = m_state, job, retry](JobResult<Reply> result) {
        if (result) {
          owner->results = std::move(result->results);
          owner->report = std::move(result->report);
          owner->receipt = std::move(result->receipt);
          owner->copyReceipt = std::move(result->copyReceipt);
        } else {
          owner->results = failedResults(*job, retry, result.error());
          owner->report = jobReport(owner->results);
        }
        owner->job = job;
        owner->retryable = job->provider ? job->provider->retryable() : job->native.retryable();
        if (owner->retryable == 0 || (!result && !retry)) {
          owner->retryable = 0;
          owner->job.reset();
        }
        owner->flush = TransferFlush::None;
        owner->finishedAt = std::chrono::steady_clock::now();
        owner->active = false;
        const auto callback = owner->changed;
        if (callback) {
          callback();
        }
      }
  );
  const auto callback = m_state->changed;
  if (callback) {
    callback();
  }
  return true;
}

bool luciole::TransferService::replay(const std::shared_ptr<const MoveReceipt>& receipt) {
  if (busy() || !receipt || receipt->size() == 0) {
    return false;
  }
  m_state->active = true;
  m_state->pauseCapable = false;
  m_state->action = TransferAction::Move;
  m_state->total = receipt->size();
  m_state->bytes.store(0);
  m_state->resetProgress(false);
  m_state->token = CancelToken{};
  m_state->results.clear();
  m_state->report.clear();
  m_state->receipt.reset();
  m_state->copyReceipt.reset();
  m_state->historyRetired = false;
  m_state->retryable = 0;
  m_state->job.reset();
  ++m_state->jobId;
  runJob<MoveReplayResult>(
      [owner = m_state, receipt, token = m_state->token] { return receipt->reverse(token, owner->meter.completed()); },
      [owner = m_state, receipt](JobResult<MoveReplayResult>&& result) {
        if (result) {
          owner->results = std::move(result->results);
          owner->receipt = std::move(result->receipt);
          owner->historyRetired = result->retireHistory;
        } else {
          owner->historyRetired = true;
          owner->results = receipt->unconfirmed(result.error());
        }
        owner->report = jobReport(owner->results);
        owner->active = false;
        const auto callback = owner->changed;
        if (callback) {
          callback();
        }
      }
  );
  const auto callback = m_state->changed;
  if (callback) {
    callback();
  }
  return true;
}

bool luciole::TransferService::replayCopy(const std::shared_ptr<const CopyReceipt>& receipt) {
  if (busy() || !receipt || receipt->size() == 0) {
    return false;
  }
  m_state->active = true;
  m_state->pauseCapable = false;
  m_state->action = receipt->action();
  m_state->total = receipt->size();
  m_state->bytes.store(0);
  m_state->resetProgress(false);
  m_state->token = CancelToken{};
  m_state->results.clear();
  m_state->report.clear();
  m_state->receipt.reset();
  m_state->copyReceipt.reset();
  m_state->historyRetired = false;
  m_state->retryable = 0;
  m_state->job.reset();
  ++m_state->jobId;
  runJob<CopyReplayResult>(
      [owner = m_state, receipt, token = m_state->token] { return receipt->reverse(token, owner->meter.completed()); },
      [owner = m_state, receipt](JobResult<CopyReplayResult>&& result) {
        if (result) {
          owner->results = std::move(result->results);
          owner->copyReceipt = std::move(result->receipt);
          owner->historyRetired = result->retireHistory;
        } else {
          owner->historyRetired = true;
          owner->results = receipt->unconfirmed(result.error());
        }
        owner->report = jobReport(owner->results);
        owner->active = false;
        const auto callback = owner->changed;
        if (callback) {
          callback();
        }
      }
  );
  const auto callback = m_state->changed;
  if (callback) {
    callback();
  }
  return true;
}

std::vector<luciole::TransferResult> luciole::runHistoryTransfer(
    const Location& source, const Location& destination, TransferAction action, OperationHistory& history,
    const CancelToken& token, std::atomic<std::uint64_t>& bytes
) {
  if (!destination.parent() || !destination.basename()) {
    throwFileError(FileErrorKind::InvalidArgument, i18n::tr("transfer.service.history-name-inexact"));
  }
  if (action == TransferAction::Link) {
    return history.replayLink(source, destination);
  }
  Job job(TransferRequest{{source}, *destination.parent(), action, false});
  const auto mounts = openTransferMounts(job, false, false, token);
  const auto choose = [&](const Location& target) -> TransferConflictChoice {
    if (history.owns(target)) {
      return TransferConflictChoice::Replace;
    }
    throwFileError(FileErrorKind::Exists, i18n::tr("transfer.service.history-name-occupied", "path", target.uri()));
  };
  transfer::Work work(
      token, bytes,
      [&](const transfer::Source&, const Location& parent, const std::string& name, const struct stat&, bool) {
        return choose(parent.child(name));
      }
  );
  work.allowMerge = false;
  work.history = std::make_shared<HistoryRevisions>();
  work.revisionObserver = [&history](const struct stat& value, bool removed) { history.observed(value, removed); };
  work.operationHistory = &history;
  work.exactTarget = destination;
  TransferMeter meter;
  if (!source.isNative() || !destination.isNative()) {
    ProviderTransfer provider(job.request, destination);
    return provider.run(
        token, bytes, meter.completed(), [&](const TransferConflict& conflict) { return choose(conflict.destination); },
        &work, false
    );
  }
  return job.native.run(job.request, work, meter);
}
