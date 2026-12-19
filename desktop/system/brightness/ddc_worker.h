#pragma once

#include "system/brightness/ddc_client.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace brightness {

  struct DdcJob {
    std::uint64_t generation = 0;
    std::uint64_t writeEpoch = 0;
    std::string displayId;
    int bus = -1;
    int targetRaw = -1;
    int maxRaw = 100;
  };

  struct WorkerCompletion {
    enum class Type : std::uint8_t {
      Detect,
      Refresh,
      Set,
    };

    Type type = Type::Detect;
    std::uint64_t generation = 0;
    std::uint64_t discoveryEpoch = 0;
    std::uint64_t writeEpoch = 0;
    std::string displayId;
    int bus = -1;
    bool success = false;
    bool timedOut = false;
    int currentRaw = -1;
    int maxRaw = 100;
    std::string detail;
    std::vector<ddc::Candidate> candidates;
    std::set<std::pair<std::string, int>> reportedDisplays;
  };

  // Owns the background DDC/CI worker thread, job/completion queues, cancellation tokens,
  // and readiness eventfd used to wake the main loop.
  class DdcWorker {
  public:
    DdcWorker();
    ~DdcWorker();

    DdcWorker(const DdcWorker&) = delete;
    DdcWorker& operator=(const DdcWorker&) = delete;

    int fd() const noexcept { return m_eventFd; }
    void stop();

    void cancelAll();
    void cancelDisplay(const std::string& displayId);
    std::shared_ptr<std::atomic<bool>> restartDiscovery();
    void scheduleDetect(ddc::DetectJob job);
    void enqueueWrite(DdcJob job);
    void enqueueRefreshes(const std::vector<DdcJob>& jobs);
    std::queue<WorkerCompletion> drain();

  private:
    void workerLoop();
    void enqueueCompletion(WorkerCompletion completion);

    int m_eventFd = -1;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::thread m_thread;
    std::shared_ptr<std::atomic<bool>> m_cancel = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<bool>> m_discoveryCancel;
    bool m_stop = false;
    std::optional<ddc::DetectJob> m_pendingDetect;
    std::unordered_map<std::string, DdcJob> m_pendingWrites;
    std::unordered_map<std::string, DdcJob> m_pendingRefreshes;
    std::queue<WorkerCompletion> m_completions;
  };

} // namespace brightness
