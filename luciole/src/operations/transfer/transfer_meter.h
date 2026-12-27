#pragma once

#include "fs/cancel_token.h"
#include "fs/location.h"
#include "operations/transfer/transfer_estimate.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace luciole {
  struct TransferProgress;
  namespace transfer {
    struct PauseState;
  }
  // What a transfer worker has done and expects to do. The worker writes, the main loop reads.
  class TransferMeter {
  public:
    // Clears every counter. History replay measures nothing, so it passes `measuring` false.
    void reset(bool measuring);
    // Sources finished, for workers that count for themselves.
    std::atomic<std::size_t>& completed() { return m_completed; }
    std::size_t completed() const { return m_completed.load(); }
    void fileDone() { m_filesDone.fetch_add(1); }
    void setCurrentName(const std::string& name) { m_currentName.store(std::make_shared<const std::string>(name)); }
    void clearCurrentName() { m_currentName.store(nullptr); }
    bool estimating() const { return m_estimating.load(); }
    void stopEstimating() { m_estimating.store(false); }
    // Measures streamed sources after executor-side overlap classification so denominators match actual work.
    // Charges the 5-second budget to network/provider scans and native classification probes without capping
    // ordinary local directory walks. A paused job parks between sources and at each published snapshot.
    void measure(
        std::span<const Location> sources, const CancelToken& token, const std::shared_ptr<transfer::PauseState>& pause,
        const SourceEstimate& initial = {}, bool regularFilesOnly = false
    );
    // A source left out of the totals, as a rename, streams bytes after all.
    void renameFellBack();
    // Fills in everything but the byte count, the total number of sources and the rates.
    void read(TransferProgress& progress) const;

  private:
    std::atomic<std::size_t> m_completed{0}, m_expectedFiles{0}, m_filesDone{0};
    std::atomic<std::uint64_t> m_expectedBytes{0};
    std::atomic<bool> m_totalsKnown{false}, m_totalsPartial{false}, m_estimating{false};
    std::atomic<std::shared_ptr<const std::string>> m_currentName;
  };
} // namespace luciole
