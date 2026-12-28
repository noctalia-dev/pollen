#include "operations/transfer/transfer_meter.h"

#include "fs/transfer_types.h"
#include "operations/transfer/transfer_copy.h"
#include "operations/transfer/transfer_service.h"

#include <algorithm>
#include <chrono>

void luciole::TransferMeter::reset(bool measuring) {
  m_completed.store(0);
  m_expectedBytes.store(0);
  m_expectedFiles.store(0);
  m_filesDone.store(0);
  m_totalsKnown.store(false);
  m_totalsPartial.store(false);
  m_estimating.store(measuring);
  m_currentName.store(nullptr);
}

void luciole::TransferMeter::measure(
    std::span<const Location> sources, const CancelToken& token, const std::shared_ptr<transfer::PauseState>& pause,
    const SourceEstimate& initial, bool regularFilesOnly
) {
  if (!m_estimating.load()) {
    return;
  }
  if (sources.empty() && initial.bytes == 0 && initial.files == 0 && !initial.partial) {
    m_estimating.store(false);
    return;
  }
  using Clock = std::chrono::steady_clock;
  auto networkRemaining = std::chrono::microseconds(5000000);
  auto nativeProbeRemaining = std::chrono::microseconds(250000);
  const auto toBudgetMs = [](std::chrono::microseconds remaining) {
    if (remaining <= std::chrono::microseconds(0)) {
      return std::chrono::milliseconds(0);
    }
    return std::chrono::milliseconds((remaining.count() + 999) / 1000);
  };
  const auto chargeBudget = [&](std::chrono::microseconds spent, bool native) {
    if (spent <= std::chrono::microseconds(0)) {
      return;
    }
    if (networkRemaining > std::chrono::microseconds(0)) {
      networkRemaining = spent >= networkRemaining ? std::chrono::microseconds(0) : networkRemaining - spent;
    } else if (native) {
      nativeProbeRemaining =
          spent >= nativeProbeRemaining ? std::chrono::microseconds(0) : nativeProbeRemaining - spent;
    }
  };
  SourceEstimate measured = initial;
  const auto publish = [this, &token, &pause](const SourceEstimate& value) {
    // Park inside the scan too: the walker reports a snapshot every 64 items.
    transfer::waitIfPaused(pause, token);
    m_expectedBytes.store(value.bytes);
    m_expectedFiles.store(value.files);
    m_totalsPartial.store(value.partial);
  };
  if (measured.bytes > 0 || measured.files > 0) {
    publish(measured);
  }
  for (const auto& source : sources) {
    transfer::waitIfPaused(pause, token);
    if (token.cancelled()) {
      measured.partial = true;
      break;
    }
    const bool native = source.isNative();
    // Phones and cameras list without a time bound, so they neither spend nor wait on the network budget.
    const bool device = !native && transferDeviceSource(source);
    if (!native && !device && networkRemaining <= std::chrono::microseconds(0)) {
      // Only skip exhausted remote sources; later local sources still contribute exact totals.
      measured.partial = true;
      continue;
    }
    if (native
        && networkRemaining <= std::chrono::microseconds(0)
        && nativeProbeRemaining <= std::chrono::microseconds(0)) {
      measured.partial = true;
      continue;
    }
    const auto budget = toBudgetMs(networkRemaining);
    const auto startedAt = Clock::now();
    const auto finished = measured;
    const auto one = estimateSource(
        source, token,
        [&publish, &finished](const auto& value) {
          auto running = finished;
          running.addBytes(value.bytes);
          running.files += value.files;
          running.partial |= value.partial;
          publish(running);
        },
        {.networkBudget = budget, .regularFilesOnly = regularFilesOnly}
    );
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - startedAt);
    if ((!native && !device) || one.network) {
      chargeBudget(elapsed, native);
    } else if (native) {
      // Charge native lstat/open/fstatfs probe time so slow kernel network mounts cannot spend the
      // full budget repeatedly across individual files while fast local trees keep the full budget.
      chargeBudget(one.probeDuration, true);
    }
    measured.addBytes(one.bytes);
    measured.files += one.files;
    measured.partial |= one.partial;
    publish(measured);
  }
  m_expectedBytes.store(measured.bytes);
  m_expectedFiles.store(measured.files);
  m_totalsPartial.store(measured.partial);
  m_estimating.store(false);
  // Avoid advertising a bogus 0-byte / 0-file denominator if every network scan timed out empty.
  if (!measured.partial || measured.bytes > 0 || measured.files > 0) {
    m_totalsKnown.store(true);
  }
}

void luciole::TransferMeter::renameFellBack() {
  if (m_expectedBytes.load() > 0 || m_expectedFiles.load() > 0) {
    m_totalsPartial.store(true);
  } else {
    m_totalsKnown.store(false);
  }
}

void luciole::TransferMeter::read(TransferProgress& progress) const {
  progress.completed = std::min(m_completed.load(), progress.total);
  progress.estimating = m_estimating.load();
  progress.partial = m_totalsPartial.load();
  const bool scanning = m_estimating.load();
  if (scanning || m_totalsKnown.load()) {
    // A running scan publishes its totals as a growing lower bound the row can show.
    progress.bytesTotal = m_expectedBytes.load();
    progress.filesTotal = m_expectedFiles.load();
    const auto done = m_filesDone.load();
    // Keep the real completed count when totals are partial lower bounds so the numerator never freezes.
    progress.files = (progress.partial || scanning) ? done : std::min(done, *progress.filesTotal);
    if (scanning) {
      progress.partial = true;
    }
  }
  if (const auto name = m_currentName.load()) {
    progress.current = *name;
  }
}
