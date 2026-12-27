#include "fs/probe/folder_probe.h"

#include "fs/blocking_workers.h"
#include "fs/gio_ptr.h"

#include <algorithm>
#include <array>
#include <gio/gio.h>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace {
  using luciole::BlockingWorkers;
  using luciole::FolderProbe;
  using luciole::FolderProbeHost;
  using luciole::GioPtr;
  using luciole::Location;
  using luciole::ProbeJob;
  using luciole::ProbeStatus;
  using luciole::recordProbeError;

  // Upper cap for slow-server backoff.
  constexpr std::chrono::milliseconds kMaxSlowProbeInterval{30'000};
  constexpr std::chrono::milliseconds kMaxSlowFallbackInterval{60'000};
  constexpr std::chrono::milliseconds kMaxSlowReconcileInterval{120'000};
  constexpr std::chrono::milliseconds kUnstampedFocusCooldown{5'000};
  constexpr std::size_t kMaxCombinedProbeEntries = 512;
  constexpr std::size_t kMaxChildrenPerProbe = 8;
  // Back off for 5, 15, then 30 seconds, scaled down for shorter probe policies.
  constexpr std::array<int, 3> kProbeErrorBackoffFactors{1, 3, 6};

  // Process-wide main-thread coordinator deduplicating periodic probes by location URI across
  // split panes, tabs, and windows, and rotating bounded visible-child in-place edit probes.
  class Coordinator {
    struct Entry : std::enable_shared_from_this<Entry> {
      std::string uri;
      Location location;
      std::optional<std::string> nativePath;
      std::unordered_map<const FolderProbe*, std::weak_ptr<FolderProbeHost>> subscribers;
      guint timer = 0;
      std::chrono::milliseconds scheduledDelay{0};
      bool running = false;
      std::uint64_t serial = 0;
      GioPtr<GCancellable> cancellable;
      std::chrono::steady_clock::time_point probeStarted;
      std::chrono::milliseconds probeInterval{std::chrono::seconds(1)};
      std::chrono::milliseconds lastProbeDuration{0};
      std::chrono::steady_clock::time_point nextFallbackAt;
      std::chrono::milliseconds fallbackInterval{std::chrono::seconds(10)};
      std::chrono::milliseconds lastFallbackDuration{0};
      std::uint8_t probeErrors = 0;
      std::size_t childCursor = 0;

      explicit Entry(Location value) : uri(value.uri()), location(std::move(value)) {
        if (uri.starts_with("file:")) {
          nativePath = location.nativePath();
        }
      }

      ~Entry() { cancel(); }

      void cancel() {
        ++serial;
        if (timer != 0) {
          g_source_remove(std::exchange(timer, 0));
        }
        if (cancellable) {
          g_cancellable_cancel(cancellable.get());
          cancellable.reset();
        }
        running = false;
      }

      std::vector<std::shared_ptr<FolderProbeHost>> liveSubscribers() {
        std::vector<std::shared_ptr<FolderProbeHost>> active;
        for (auto it = subscribers.begin(); it != subscribers.end();) {
          if (auto owner = it->second.lock(); owner && owner->canProbe()) {
            active.push_back(std::move(owner));
            ++it;
          } else {
            it = subscribers.erase(it);
          }
        }
        std::ranges::sort(active, [](const auto& a, const auto& b) { return a.get() < b.get(); });
        return active;
      }

      struct Cadence {
        std::chrono::milliseconds minInterval{std::chrono::seconds(1)};
        std::chrono::milliseconds maxInterval{std::chrono::seconds(5)};
        std::chrono::milliseconds fallbackMinInterval{std::chrono::seconds(10)};
        std::chrono::milliseconds fallbackMaxInterval{std::chrono::seconds(30)};
        std::chrono::milliseconds reconcileMinInterval{std::chrono::seconds(30)};
        std::chrono::milliseconds reconcileMaxInterval{std::chrono::seconds(60)};
        bool anyUnstamped = false;
        bool allUnstamped = true;
        bool anyNeedsFastTick = false;
        bool useProviderProbe = false;
        bool fastFallbackMode = false;
        bool wantsFallbackEnum = false;
      };

      Cadence computeCadence(const std::vector<std::shared_ptr<FolderProbeHost>>& active) const {
        Cadence cadence;
        bool first = true;
        bool anyForceProvider = false;
        bool anyNonAuthoritative = false;
        for (const auto& owner : active) {
          const auto minVal = owner->probe().policy().minInterval;
          const auto maxVal = owner->probe().policy().maxInterval;
          const auto fbMin = owner->probe().policy().fallbackMinInterval;
          const auto fbMax = owner->probe().policy().fallbackMaxInterval;
          const auto recMin = owner->probe().policy().reconcileMinInterval;
          const auto recMax = owner->probe().policy().reconcileMaxInterval;
          if (first) {
            cadence.minInterval = minVal;
            cadence.maxInterval = maxVal;
            cadence.fallbackMinInterval = fbMin;
            cadence.fallbackMaxInterval = fbMax;
            cadence.reconcileMinInterval = recMin;
            cadence.reconcileMaxInterval = recMax;
            first = false;
          } else {
            cadence.minInterval = std::min(cadence.minInterval, minVal);
            cadence.maxInterval = std::min(cadence.maxInterval, maxVal);
            cadence.fallbackMinInterval = std::min(cadence.fallbackMinInterval, fbMin);
            cadence.fallbackMaxInterval = std::min(cadence.fallbackMaxInterval, fbMax);
            cadence.reconcileMinInterval = std::min(cadence.reconcileMinInterval, recMin);
            cadence.reconcileMaxInterval = std::min(cadence.reconcileMaxInterval, recMax);
          }
          if (!owner->probe().stampSupported()) {
            cadence.anyUnstamped = true;
          } else {
            cadence.allUnstamped = false;
          }
          if (owner->probe().stampSupported() || owner->hasProbeChildren()) {
            cadence.anyNeedsFastTick = true;
          }
          if (owner->probe().policy().forceProviderProbe) {
            anyForceProvider = true;
          }
          if (owner->probe().stampDistrusted()) {
            anyNonAuthoritative = true;
          }
        }
        cadence.useProviderProbe = !nativePath || anyForceProvider;
        cadence.fastFallbackMode = cadence.anyUnstamped || anyNonAuthoritative;
        cadence.wantsFallbackEnum = cadence.fastFallbackMode || cadence.useProviderProbe;
        return cadence;
      }

      std::chrono::milliseconds effectiveFallbackDelay(const Cadence& cadence) const {
        const auto minVal = cadence.fastFallbackMode ? cadence.fallbackMinInterval : cadence.reconcileMinInterval;
        const auto maxVal = cadence.fastFallbackMode ? cadence.fallbackMaxInterval : cadence.reconcileMaxInterval;
        const auto slowCap = cadence.fastFallbackMode ? kMaxSlowFallbackInterval : kMaxSlowReconcileInterval;
        return std::clamp(std::max(fallbackInterval, 10 * lastFallbackDuration), minVal, std::max(maxVal, slowCap));
      }

      void schedule() {
        const auto active = liveSubscribers();
        if (active.empty() || running) {
          return;
        }
        const auto cadence = computeCadence(active);
        const auto now = std::chrono::steady_clock::now();
        std::chrono::milliseconds delay{0};
        if (probeErrors > 0) {
          delay = kProbeErrorBackoffFactors[probeErrors - 1]
              * std::min(std::chrono::milliseconds{5000}, cadence.maxInterval);
        } else {
          const auto fastDelay = std::clamp(
              std::max(probeInterval, 10 * lastProbeDuration), cadence.minInterval,
              std::max(cadence.maxInterval, kMaxSlowProbeInterval)
          );
          if (cadence.wantsFallbackEnum) {
            const auto fbDelay = effectiveFallbackDelay(cadence);
            if (nextFallbackAt == std::chrono::steady_clock::time_point{}) {
              nextFallbackAt = now + fbDelay;
            }
            const auto untilFallback = nextFallbackAt > now
                ? std::chrono::duration_cast<std::chrono::milliseconds>(nextFallbackAt - now)
                : std::chrono::milliseconds{0};
            if (!cadence.anyNeedsFastTick) {
              delay = std::max(untilFallback, std::chrono::milliseconds{10});
            } else {
              delay = std::min(fastDelay, std::max(untilFallback, cadence.minInterval));
            }
          } else {
            delay = fastDelay;
          }
        }
        if (timer != 0) {
          if (delay >= scheduledDelay) {
            return;
          }
          g_source_remove(std::exchange(timer, 0));
        }
        scheduledDelay = delay;
        const auto fire = [](gpointer data) -> gboolean {
          if (const auto self = static_cast<std::weak_ptr<Entry>*>(data)->lock()) {
            self->timer = 0;
            self->start();
          }
          return G_SOURCE_REMOVE;
        };
        auto* payload = new std::weak_ptr<Entry>(weak_from_this());
        auto destroy = [](gpointer data) { delete static_cast<std::weak_ptr<Entry>*>(data); };
        if (delay >= std::chrono::seconds(1) && delay.count() % 1000 == 0) {
          timer = g_timeout_add_seconds_full(
              G_PRIORITY_LOW, static_cast<guint>(delay.count() / 1000), fire, payload, destroy
          );
        } else {
          timer = g_timeout_add_full(G_PRIORITY_LOW, static_cast<guint>(delay.count()), fire, payload, destroy);
        }
      }

      static std::vector<std::string>
      collectChildCandidates(const std::vector<std::shared_ptr<FolderProbeHost>>& active) {
        std::vector<std::vector<std::string>> perSubscriber;
        perSubscriber.reserve(active.size());
        for (const auto& owner : active) {
          auto names = owner->probeChildNames();
          if (!names.empty()) {
            perSubscriber.push_back(std::move(names));
          }
        }
        std::vector<std::string> candidates;
        std::unordered_set<std::string> seen;
        for (std::size_t pos = 0; candidates.size() < kMaxCombinedProbeEntries; ++pos) {
          bool anyAtPos = false;
          for (const auto& list : perSubscriber) {
            if (pos < list.size()) {
              anyAtPos = true;
              if (seen.insert(list[pos]).second) {
                candidates.push_back(list[pos]);
                if (candidates.size() >= kMaxCombinedProbeEntries) {
                  break;
                }
              }
            }
          }
          if (!anyAtPos) {
            break;
          }
        }
        return candidates;
      }

      std::pair<std::vector<std::string>, std::size_t>
      selectChildBatch(const std::vector<std::string>& candidates) const {
        if (candidates.empty()) {
          return {{}, childCursor};
        }
        const std::size_t count = candidates.size();
        const std::size_t limit = std::min(count, kMaxChildrenPerProbe);
        std::size_t idx = childCursor % count;
        std::vector<std::string> batch;
        batch.reserve(limit);
        for (std::size_t i = 0; i < limit; ++i) {
          batch.push_back(candidates[idx]);
          idx = (idx + 1) % count;
        }
        return {std::move(batch), idx};
      }

      void start() {
        const auto active = liveSubscribers();
        if (active.empty() || running) {
          return;
        }
        const auto cadence = computeCadence(active);
        const auto now = std::chrono::steady_clock::now();
        if (timer != 0) {
          g_source_remove(std::exchange(timer, 0));
        }
        running = true;
        probeStarted = now;
        const auto runSerial = ++serial;
        cancellable.reset(g_cancellable_new());

        auto job = std::make_shared<ProbeJob>(location);
        job->nativePath = cadence.useProviderProbe ? std::nullopt : nativePath;
        job->allKnownUnstamped = cadence.allUnstamped;
        const auto fbMin = cadence.fastFallbackMode ? cadence.fallbackMinInterval : cadence.reconcileMinInterval;
        const auto slack = std::min({std::chrono::milliseconds{500}, cadence.minInterval / 2, fbMin / 2});
        job->enumerateFallback = cadence.wantsFallbackEnum
            && (!cadence.anyNeedsFastTick
                || (nextFallbackAt != std::chrono::steady_clock::time_point{} && now + slack >= nextFallbackAt));
        for (const auto& owner : active) {
          if (owner->probe().policy().forceUnstamped) {
            job->forceUnstamped = true;
          }
          if (owner->probe().policy().forceStaticStamp) {
            job->forceStaticStamp = true;
          }
          const auto target = owner->probeTarget();
          if (target.automount) {
            job->hasAutomount = true;
            if (target.mountConfig && !job->mountConfig) {
              job->mountConfig = target.mountConfig;
            }
            if (owner->probe().policy().automountMountedCheck && !job->automountMountedCheck) {
              job->automountMountedCheck = owner->probe().policy().automountMountedCheck;
            }
          }
          if (owner->probe().policy().probeDeviceOverride && !job->deviceOverride) {
            job->deviceOverride = owner->probe().policy().probeDeviceOverride;
          }
          if (target.device && !std::ranges::contains(job->expectedDevices, *target.device)) {
            job->expectedDevices.push_back(*target.device);
          }
          if (const auto& stamp = owner->probe().stamp()) {
            if (!std::ranges::contains(job->knownStamps, *stamp)) {
              job->knownStamps.push_back(*stamp);
            }
          } else {
            job->anyUnstamped = true;
          }
        }
        const auto candidates = collectChildCandidates(active);
        auto [batch, nextCursor] = selectChildBatch(candidates);
        job->childNames = std::move(batch);
        job->nextCursor = nextCursor;
        if (job->enumerateFallback && !job->nativePath && !candidates.empty()) {
          job->wantedChildren.reserve(candidates.size());
          for (const auto& name : candidates) {
            job->wantedChildren.insert(name);
          }
        }

        struct ProbeReply {
          std::weak_ptr<Entry> entry;
          std::uint64_t serial = 0;
          std::shared_ptr<ProbeJob> job;
        };
        BlockingWorkers::probes().run(
            [weak = weak_from_this(), runSerial, job = std::move(job)] mutable {
              const auto self = weak.lock();
              if (!self || self->serial != runSerial || !self->cancellable) {
                return false;
              }
              auto* task = g_task_new(
                  nullptr, self->cancellable.get(),
                  [](GObject*, GAsyncResult*, gpointer data) {
                    const std::unique_ptr<ProbeReply> reply(static_cast<ProbeReply*>(data));
                    BlockingWorkers::probes().finished();
                    if (const auto owner = reply->entry.lock()) {
                      owner->finished(reply->serial, *reply->job);
                    }
                  },
                  new ProbeReply{.entry = weak, .serial = runSerial, .job = job}
              );
              g_task_set_task_data(task, new std::shared_ptr<ProbeJob>(std::move(job)), [](gpointer data) {
                delete static_cast<std::shared_ptr<ProbeJob>*>(data);
              });
              g_task_run_in_thread(task, [](GTask* workerTask, gpointer, gpointer data, GCancellable* cancelToken) {
                runProbe(**static_cast<std::shared_ptr<ProbeJob>*>(data), cancelToken);
                g_task_return_boolean(workerTask, TRUE);
              });
              g_object_unref(task);
              return true;
            },
            [weak = weak_from_this(), runSerial] {
              if (const auto self = weak.lock(); self && self->serial == runSerial) {
                self->running = false;
                self->cancellable.reset();
                recordProbeError(self->probeErrors);
                self->schedule();
              }
            }
        );
      }

      void finished(std::uint64_t runSerial, const ProbeJob& job) {
        if (runSerial != serial || job.cancelled) {
          return;
        }
        running = false;
        cancellable.reset();
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - probeStarted);
        if (job.enumerated) {
          lastFallbackDuration = elapsed;
        } else {
          lastProbeDuration = elapsed;
        }
        if (job.probedChildren) {
          childCursor = job.nextCursor;
        }
        const auto active = liveSubscribers();
        if (active.empty()) {
          return;
        }
        for (const auto& owner : active) {
          if (owner->probe().policy().onProbe) {
            owner->probe().policy().onProbe();
          }
        }
        if (job.status == ProbeStatus::Unmounted) {
          bool anyRemounted = false;
          for (const auto& owner : active) {
            anyRemounted = owner->probeUnmounted() || anyRemounted;
          }
          const auto remaining = liveSubscribers();
          if (remaining.empty()) {
            return;
          }
          const auto cadence = computeCadence(remaining);
          if (anyRemounted) {
            probeErrors = 0;
            probeInterval = cadence.minInterval;
          } else {
            probeInterval = std::min(probeInterval * 2, cadence.maxInterval);
          }
          schedule();
          return;
        }
        if (job.status == ProbeStatus::Failed) {
          recordProbeError(probeErrors);
          schedule();
          return;
        }
        probeErrors = 0;
        bool anyChanged = false;
        bool anyStampChanged = false;
        bool anyNonAuthoritative = false;
        for (const auto& owner : active) {
          const auto reaction = owner->probed(job);
          anyChanged = anyChanged || reaction.changed;
          anyStampChanged = anyStampChanged || reaction.stampChanged;
          anyNonAuthoritative = anyNonAuthoritative || reaction.stampMissedChange;
        }
        if (anyStampChanged) {
          for (const auto& owner : active) {
            owner->probe().setStampDistrusted(false);
          }
        } else if (anyNonAuthoritative) {
          for (const auto& owner : active) {
            if (owner->probe().stampSupported()) {
              owner->probe().setStampDistrusted(true);
            }
          }
        }
        const auto remaining = liveSubscribers();
        const auto cadence = computeCadence(remaining.empty() ? active : remaining);
        probeInterval = anyChanged ? cadence.minInterval : std::min(probeInterval * 2, cadence.maxInterval);
        const auto fbMin = cadence.fastFallbackMode ? cadence.fallbackMinInterval : cadence.reconcileMinInterval;
        const auto fbMax = cadence.fastFallbackMode ? cadence.fallbackMaxInterval : cadence.reconcileMaxInterval;
        if (job.enumerated) {
          fallbackInterval =
              (anyChanged || anyNonAuthoritative) ? fbMin : std::clamp(fallbackInterval * 2, fbMin, fbMax);
          nextFallbackAt = now + effectiveFallbackDelay(cadence);
        } else if (
            cadence.wantsFallbackEnum && (anyStampChanged || nextFallbackAt == std::chrono::steady_clock::time_point{})
        ) {
          fallbackInterval = fbMin;
          nextFallbackAt = now + effectiveFallbackDelay(cadence);
        }
        if (remaining.empty()) {
          return;
        }
        schedule();
      }
    };

  public:
    static Coordinator& shared() {
      static auto* coordinator = new Coordinator;
      return *coordinator;
    }

    void subscribe(const std::shared_ptr<FolderProbeHost>& host, bool kickImmediate) {
      const auto& probe = host->probe();
      const auto& policy = probe.policy();
      const auto& location = host->probeLocation();
      auto& entry = m_entries[location.uri()];
      if (!entry) {
        entry = std::make_shared<Entry>(location);
        entry->probeInterval = policy.minInterval;
        entry->fallbackInterval = (probe.stampSupported() && !probe.stampDistrusted()) ? policy.reconcileMinInterval
                                                                                       : policy.fallbackMinInterval;
      }
      entry->subscribers[&probe] = host;
      if (kickImmediate) {
        const auto now = std::chrono::steady_clock::now();
        entry->probeErrors = 0;
        entry->probeInterval = policy.minInterval;
        if (!probe.stampSupported()) {
          entry->fallbackInterval = policy.fallbackMinInterval;
          entry->nextFallbackAt = now;
        } else if (probe.stampDistrusted()) {
          const auto focusCooldown = std::min(kUnstampedFocusCooldown, policy.fallbackMinInterval);
          entry->fallbackInterval = policy.fallbackMinInterval;
          if (now - probe.lastChecked() >= focusCooldown) {
            entry->nextFallbackAt = now;
          } else if (entry->nextFallbackAt == std::chrono::steady_clock::time_point{}) {
            entry->nextFallbackAt = now + policy.fallbackMinInterval;
          }
        } else if (!entry->nativePath || policy.forceProviderProbe) {
          if (now - probe.lastChecked() >= policy.reconcileMinInterval) {
            entry->fallbackInterval = policy.reconcileMinInterval;
            entry->nextFallbackAt = now;
          } else if (entry->nextFallbackAt == std::chrono::steady_clock::time_point{}) {
            entry->nextFallbackAt = now + policy.reconcileMinInterval;
          }
        }
        if (!entry->running) {
          entry->start();
          return;
        }
      } else if (const auto errors = host->probeTarget().scanErrors; errors > 0) {
        entry->probeErrors = std::max(entry->probeErrors, errors);
      }
      entry->schedule();
    }

    void unsubscribe(const FolderProbe* probe, const std::string& uri) {
      const auto found = m_entries.find(uri);
      if (found == m_entries.end()) {
        return;
      }
      auto& entry = found->second;
      entry->subscribers.erase(probe);
      if (entry->liveSubscribers().empty()) {
        entry->cancel();
        m_entries.erase(found);
      }
    }

    void onActivity(const std::string& uri) {
      const auto found = m_entries.find(uri);
      if (found == m_entries.end()) {
        return;
      }
      auto& entry = found->second;
      const auto active = entry->liveSubscribers();
      if (active.empty()) {
        entry->cancel();
        m_entries.erase(found);
        return;
      }
      const auto cadence = entry->computeCadence(active);
      entry->probeErrors = 0;
      entry->probeInterval = cadence.minInterval;
      entry->fallbackInterval = cadence.fastFallbackMode ? cadence.fallbackMinInterval : cadence.reconcileMinInterval;
      if (cadence.wantsFallbackEnum) {
        entry->nextFallbackAt = std::chrono::steady_clock::now() + entry->effectiveFallbackDelay(cadence);
      }
    }

  private:
    std::unordered_map<std::string, std::shared_ptr<Entry>> m_entries;
  };
} // namespace

void luciole::recordProbeError(std::uint8_t& errors) {
  if (errors < kProbeErrorBackoffFactors.size()) {
    ++errors;
  }
}

void luciole::FolderProbe::setPolicy(Policy policy) {
  constexpr std::chrono::milliseconds kShortest{10};
  policy.minInterval = std::max(policy.minInterval, kShortest);
  policy.maxInterval = std::max(policy.maxInterval, policy.minInterval);
  policy.fallbackMinInterval = std::max(policy.fallbackMinInterval, kShortest);
  policy.fallbackMaxInterval = std::max(policy.fallbackMaxInterval, policy.fallbackMinInterval);
  policy.reconcileMinInterval = std::max(policy.reconcileMinInterval, kShortest);
  policy.reconcileMaxInterval = std::max(policy.reconcileMaxInterval, policy.reconcileMinInterval);
  m_policy = std::move(policy);
  if (m_policy.forceStaticStamp) {
    m_stampSupported = true;
    m_stamp = staticDirectoryStamp();
  } else if (m_policy.forceUnstamped) {
    m_stampSupported = false;
    m_stampDistrusted = false;
    m_stamp.reset();
  }
}

void luciole::FolderProbe::reset() {
  m_stamp.reset();
  m_stampSupported = true;
  m_stampDistrusted = false;
}

void luciole::FolderProbe::updateStamp(const DirectoryStamp& stamp) {
  if (m_policy.forceStaticStamp) {
    m_stampSupported = true;
    m_stamp = staticDirectoryStamp();
    return;
  }
  m_stampSupported = !m_policy.forceUnstamped && stamp.usable();
  if (!m_stampSupported) {
    m_stampDistrusted = false;
    m_stamp.reset();
    return;
  }
  if (m_stamp && *m_stamp != stamp) {
    m_stampDistrusted = false;
  }
  m_stamp = stamp;
}

luciole::FolderProbe::StampMatch luciole::FolderProbe::compareStamp(const std::optional<DirectoryStamp>& stamp) {
  if (!m_policy.forceUnstamped && stamp && stamp->usable()) {
    if (!m_stamp) {
      m_stamp = *stamp;
      return StampMatch::Unknown;
    }
    if (*stamp != *m_stamp) {
      m_stampDistrusted = false;
      return StampMatch::Changed;
    }
    return StampMatch::Same;
  }
  if (stamp && !m_policy.forceStaticStamp) {
    m_stampSupported = false;
    m_stampDistrusted = false;
    m_stamp.reset();
  }
  return StampMatch::Unknown;
}

bool luciole::FolderProbe::focusCheckDue(std::chrono::steady_clock::time_point now) const {
  const auto cooldown = m_stampSupported ? std::min(std::chrono::milliseconds{1000}, m_policy.minInterval / 2)
                                         : std::min(kUnstampedFocusCooldown, m_policy.fallbackMinInterval);
  return now - m_lastChecked >= cooldown;
}

void luciole::FolderProbe::sync(const std::shared_ptr<FolderProbeHost>& host, bool kickImmediate) {
  if (!host->canProbe()) {
    stop();
    return;
  }
  if (const auto& uri = host->probeLocation().uri(); m_uri != uri) {
    stop();
    m_uri = uri;
  }
  Coordinator::shared().subscribe(host, kickImmediate);
}

void luciole::FolderProbe::stop() {
  if (!m_uri.empty()) {
    Coordinator::shared().unsubscribe(this, std::exchange(m_uri, {}));
  }
}

void luciole::FolderProbe::notifyActivity(const Location& location) {
  Coordinator::shared().onActivity(location.uri());
}
