#pragma once

#include "calendar/calendar_types.h"
#include "calendar/sync_failure.h"

#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace calendar {

  // Reads vdir (vdirsyncer) accounts on a worker thread: discovers collections, applies the configured
  // calendar selection and loads events in the sync window.
  class VdirWorker : public std::enable_shared_from_this<VdirWorker> {
  public:
    struct Request {
      std::string accountId;
      std::string displayName;
      std::string color;
      std::vector<std::string> configuredCalendars;
      std::filesystem::path rootPath;
      std::chrono::system_clock::time_point windowStart;
      std::chrono::system_clock::time_point windowEnd;
      std::function<void(
          SyncFailure failure, std::vector<CalendarSource> sources, std::vector<std::filesystem::path> watchedPaths,
          std::vector<CalendarEvent> events
      )>
          callback;
    };

    VdirWorker();
    ~VdirWorker();

    // Queues a scan; false once stopping. The callback runs on the main loop unless stopped first.
    bool enqueue(Request request);
    void stop();

  private:
    [[nodiscard]] bool accepting() const;
    void workerLoop(std::stop_token stopToken);
    void deliver(
        Request request, SyncFailure failure, std::vector<CalendarSource> sources,
        std::vector<std::filesystem::path> watchedPaths, std::vector<CalendarEvent> events
    );

    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<Request> m_requests;
    bool m_stopping = false;
    std::jthread m_worker;
  };

} // namespace calendar
