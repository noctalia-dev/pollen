#include "system/brightness/ddc_worker.h"

#include "core/log.h"

#include <algorithm>
#include <chrono>
#include <sys/eventfd.h>
#include <unistd.h>

namespace brightness {

  namespace {
    constexpr Logger kLog("brightness");
  } // namespace

  DdcWorker::DdcWorker() {
    m_eventFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (m_eventFd < 0) {
      kLog.warn("eventfd failed, asynchronous DDC brightness updates will be disabled");
    }
    m_thread = std::thread([this] { workerLoop(); });
  }

  DdcWorker::~DdcWorker() {
    stop();
    if (m_eventFd >= 0) {
      ::close(m_eventFd);
    }
  }

  void DdcWorker::stop() {
    m_cancel->store(true, std::memory_order_relaxed);
    {
      std::scoped_lock lock(m_mutex);
      m_stop = true;
      if (m_discoveryCancel != nullptr) {
        m_discoveryCancel->store(true, std::memory_order_relaxed);
      }
      m_pendingDetect.reset();
      m_pendingWrites.clear();
      m_pendingRefreshes.clear();
      m_cv.notify_all();
    }
    if (m_thread.joinable()) {
      m_thread.join();
    }
  }

  void DdcWorker::cancelAll() {
    std::scoped_lock lock(m_mutex);
    m_pendingWrites.clear();
    m_pendingRefreshes.clear();
    if (m_discoveryCancel != nullptr) {
      m_discoveryCancel->store(true, std::memory_order_relaxed);
    }
    m_pendingDetect.reset();
    m_cv.notify_all();
  }

  void DdcWorker::cancelDisplay(const std::string& displayId) {
    std::scoped_lock lock(m_mutex);
    m_pendingWrites.erase(displayId);
    m_pendingRefreshes.erase(displayId);
  }

  std::shared_ptr<std::atomic<bool>> DdcWorker::restartDiscovery() {
    std::scoped_lock lock(m_mutex);
    if (m_discoveryCancel != nullptr) {
      m_discoveryCancel->store(true, std::memory_order_relaxed);
    }
    m_discoveryCancel = std::make_shared<std::atomic<bool>>(false);
    m_pendingDetect.reset();
    m_cv.notify_all();
    return m_discoveryCancel;
  }

  void DdcWorker::scheduleDetect(ddc::DetectJob job) {
    std::scoped_lock lock(m_mutex);
    if (!job.cancel) {
      job.cancel = m_discoveryCancel;
    }
    m_pendingDetect = std::move(job);
    m_cv.notify_all();
  }

  void DdcWorker::enqueueWrite(DdcJob job) {
    std::scoped_lock lock(m_mutex);
    m_pendingRefreshes.erase(job.displayId);
    m_pendingWrites[job.displayId] = std::move(job);
    m_cv.notify_all();
  }

  void DdcWorker::enqueueRefreshes(const std::vector<DdcJob>& jobs) {
    std::scoped_lock lock(m_mutex);
    for (const auto& job : jobs) {
      if (!m_pendingWrites.contains(job.displayId)) {
        m_pendingRefreshes[job.displayId] = job;
      }
    }
    m_cv.notify_all();
  }

  std::queue<WorkerCompletion> DdcWorker::drain() {
    if (m_eventFd >= 0) {
      std::uint64_t value = 0;
      while (::read(m_eventFd, &value, sizeof(value)) > 0) {
      }
    }
    std::queue<WorkerCompletion> ready;
    {
      std::scoped_lock lock(m_mutex);
      std::swap(ready, m_completions);
    }
    return ready;
  }

  void DdcWorker::workerLoop() {
    while (true) {
      std::optional<ddc::DetectJob> detectJob;
      std::optional<DdcJob> writeJob;
      std::optional<DdcJob> refreshJob;

      {
        std::unique_lock lock(m_mutex);
        while (true) {
          if (m_stop) {
            return;
          }
          if (!m_pendingWrites.empty()) {
            auto it = m_pendingWrites.begin();
            writeJob = it->second;
            m_pendingWrites.erase(it);
            m_pendingRefreshes.erase(writeJob->displayId);
            break;
          }
          if (m_pendingDetect.has_value() && m_pendingDetect->dueAt <= std::chrono::steady_clock::now()) {
            detectJob = std::move(m_pendingDetect);
            m_pendingDetect.reset();
            break;
          }
          if (!m_pendingRefreshes.empty()) {
            auto it = m_pendingRefreshes.begin();
            refreshJob = it->second;
            m_pendingRefreshes.erase(it);
            break;
          }
          if (m_pendingDetect.has_value()) {
            const auto dueAt = m_pendingDetect->dueAt;
            m_cv.wait_until(lock, dueAt);
          } else {
            m_cv.wait(lock);
          }
        }
      }

      if (detectJob.has_value()) {
        WorkerCompletion completion;
        completion.type = WorkerCompletion::Type::Detect;
        completion.generation = detectJob->generation;
        completion.discoveryEpoch = detectJob->discoveryEpoch;
        std::string detail;
        auto result = ddc::detectDisplays(ddc::kDetectTimeout, *detectJob, &detail);
        completion.candidates = std::move(result.candidates);
        completion.reportedDisplays = std::move(result.reportedDisplays);
        completion.detail = std::move(detail);
        enqueueCompletion(std::move(completion));
        continue;
      }

      if (writeJob.has_value()) {
        WorkerCompletion completion;
        completion.type = WorkerCompletion::Type::Set;
        completion.generation = writeJob->generation;
        completion.writeEpoch = writeJob->writeEpoch;
        completion.displayId = writeJob->displayId;
        completion.bus = writeJob->bus;

        auto args = ddc::baseArgs(writeJob->bus);
        args.emplace_back("--noverify");
        args.emplace_back("setvcp");
        args.emplace_back("10");
        args.push_back(std::to_string(std::clamp(writeJob->targetRaw, 0, std::max(1, writeJob->maxRaw))));

        const ddc::CommandResult result = ddc::runCommandCapture(args, ddc::kSetTimeout, m_cancel);
        completion.timedOut = result.timedOut;
        completion.detail = result.output;
        completion.success = result.launched && !result.timedOut && !result.cancelled && result.exitCode == 0;
        completion.currentRaw = writeJob->targetRaw;
        completion.maxRaw = writeJob->maxRaw;

        enqueueCompletion(std::move(completion));
        continue;
      }

      if (refreshJob.has_value()) {
        WorkerCompletion completion;
        completion.type = WorkerCompletion::Type::Refresh;
        completion.generation = refreshJob->generation;
        completion.writeEpoch = refreshJob->writeEpoch;
        completion.displayId = refreshJob->displayId;
        completion.bus = refreshJob->bus;

        std::string detail;
        const auto brightness = ddc::queryBrightness(refreshJob->bus, ddc::kQueryTimeout, &detail, m_cancel);
        completion.detail = std::move(detail);
        completion.success = brightness.has_value();
        if (brightness.has_value()) {
          completion.currentRaw = brightness->first;
          completion.maxRaw = brightness->second;
        }

        enqueueCompletion(std::move(completion));
      }
    }
  }

  void DdcWorker::enqueueCompletion(WorkerCompletion completion) {
    {
      std::scoped_lock lock(m_mutex);
      m_completions.push(std::move(completion));
    }

    if (m_eventFd >= 0) {
      const std::uint64_t one = 1;
      const ssize_t ignored = ::write(m_eventFd, &one, sizeof(one));
      (void)ignored;
    }
  }

} // namespace brightness
