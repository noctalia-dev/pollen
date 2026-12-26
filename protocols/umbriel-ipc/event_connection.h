#pragma once

#include "client.h"

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pollen::umbriel::ipc {
  class EventConnection {
  public:
    // A refused message invalidates the stream. No new snapshot until delivery accepts "reset".
    using Delivery = std::function<bool(std::string_view, nlohmann::json&&)>;

    EventConnection(const std::vector<std::string>& events, Delivery delivery);
    ~EventConnection();
    EventConnection(const EventConnection&) = delete;
    EventConnection& operator=(const EventConnection&) = delete;

    // Poll for POLLIN when connected, otherwise dispatch(0) at the reconnect deadline.
    int fd() const { return m_fd; }
    int pollTimeoutMs() const;
    void dispatch(short revents);

  private:
    using Clock = std::chrono::steady_clock;
    void subscribe();
    void retry();
    bool readEvents();
    bool handleLine(std::string_view line);

    std::string m_request;
    Delivery m_delivery;
    int m_fd = -1;
    std::string m_partial;
    bool m_resetPending = false;
    Clock::time_point m_nextAttempt;
    std::chrono::seconds m_backoff{1};
  };

  // Delivers the initial snapshot and subsequent transitions. A lost or invalid stream clears the snapshot.
  EventConnection subscribeLock(std::function<void(std::optional<LockSnapshot>)> changed);
} // namespace pollen::umbriel::ipc
