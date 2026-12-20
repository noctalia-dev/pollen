#include "calendar/vdir_worker.h"

#include "calendar/calendar_discovery_state.h"
#include "calendar/vdir_reader.h"
#include "core/deferred_call.h"
#include "core/log.h"

#include <algorithm>
#include <iterator>

namespace {

  constexpr Logger kLog("calendar");
  // Ceiling on the events one vdir account may contribute. A vdir tree is arbitrary user data with no
  // server-side bound, so the read stops here rather than growing the snapshot without limit.
  constexpr std::size_t kMaxVdirEventsPerAccount = 100'000;

} // namespace

namespace calendar {

  VdirWorker::VdirWorker() : m_worker([this](std::stop_token stopToken) { workerLoop(std::move(stopToken)); }) {}

  VdirWorker::~VdirWorker() { stop(); }

  bool VdirWorker::enqueue(Request request) {
    {
      std::scoped_lock lock(m_mutex);
      if (m_stopping) {
        return false;
      }
      m_requests.push_back(std::move(request));
    }
    m_cv.notify_one();
    return true;
  }

  void VdirWorker::stop() {
    m_worker.request_stop();
    {
      std::scoped_lock lock(m_mutex);
      m_stopping = true;
      m_requests.clear();
    }
    m_cv.notify_one();
    if (m_worker.joinable()) {
      m_worker.join();
    }
  }

  bool VdirWorker::accepting() const {
    std::scoped_lock lock(m_mutex);
    return !m_stopping;
  }

  void VdirWorker::deliver(
      Request request, SyncFailure failure, std::vector<CalendarSource> sources,
      std::vector<std::filesystem::path> watchedPaths, std::vector<CalendarEvent> events
  ) {
    const std::weak_ptr<VdirWorker> weak = weak_from_this();
    DeferredCall::callLater([weak, cb = std::move(request.callback), failure, sources = std::move(sources),
                             watchedPaths = std::move(watchedPaths), events = std::move(events)] mutable {
      const auto state = weak.lock();
      if (!state || !state->accepting()) {
        return;
      }
      cb(failure, std::move(sources), std::move(watchedPaths), std::move(events));
    });
  }

  void VdirWorker::workerLoop(std::stop_token stopToken) {
    while (true) {
      Request request;
      {
        std::unique_lock lock(m_mutex);
        m_cv.wait(lock, [this, &stopToken] { return m_stopping || stopToken.stop_requested() || !m_requests.empty(); });
        if (m_stopping || stopToken.stop_requested()) {
          return;
        }
        request = std::move(m_requests.front());
        m_requests.pop_front();
      }

      std::error_code ec;
      if (!std::filesystem::exists(request.rootPath, ec) || !std::filesystem::is_directory(request.rootPath, ec)) {
        kLog.warn(
            "vdir account {} path does not exist or is not a directory: {}", request.accountId,
            request.rootPath.string()
        );
        deliver(std::move(request), SyncFailure::NotFound, {}, {}, {});
        continue;
      }

      auto collections = discoverVdirCollections(request.rootPath);
      if (collections.empty()) {
        kLog.warn("vdir account {} found no calendar collections in {}", request.accountId, request.rootPath.string());
        const auto rootPath = request.rootPath;
        deliver(std::move(request), SyncFailure::NoCalendars, {}, {rootPath}, {});
        continue;
      }

      std::vector<CalendarSource> sources;
      sources.reserve(collections.size());
      std::vector<std::filesystem::path> watchedPaths;
      watchedPaths.reserve(collections.size() + 1);
      watchedPaths.push_back(request.rootPath);

      for (const auto& col : collections) {
        sources.push_back({
            .id = col.id,
            .name = col.name,
        });
        watchedPaths.push_back(col.path);
      }

      const std::vector<std::string> selectedIds = selectedCalendarSourceIds(sources, request.configuredCalendars);
      std::erase_if(collections, [&](const VdirCollection& col) {
        return !std::ranges::contains(selectedIds, col.id);
      });

      std::vector<CalendarEvent> allEvents;
      std::size_t remainingEvents = kMaxVdirEventsPerAccount;
      for (auto& col : collections) {
        if (stopToken.stop_requested()) {
          return;
        }
        if (!request.displayName.empty() && collections.size() == 1) {
          col.name = request.displayName;
        }
        if (!request.color.empty()) {
          col.colorHex = request.color;
        }
        auto events = loadVdirCollectionEvents(col, request.windowStart, request.windowEnd, remainingEvents, stopToken);
        allEvents.insert(
            allEvents.end(), std::make_move_iterator(events.begin()), std::make_move_iterator(events.end())
        );
      }

      if (stopToken.stop_requested()) {
        return;
      }

      deliver(std::move(request), SyncFailure::None, std::move(sources), std::move(watchedPaths), std::move(allEvents));
    }
  }

} // namespace calendar
