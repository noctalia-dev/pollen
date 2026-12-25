#pragma once

#include "platform/service_job.h"

#include <functional>
#include <optional>
#include <utility>

namespace pollen {
  // The state of a service, read off the UI thread one request at a time.
  template <typename State> class ServiceState {
  public:
    // `read` runs on a worker. `ready` follows every reply, changed or not.
    ServiceState(State (*read)(), std::function<void()> ready) : m_read(read), m_ready(std::move(ready)) {}

    // Empty until the first reply.
    const std::optional<State>& latest() const { return m_latest; }

    void refresh() {
      if (!m_job.pending()) {
        start();
      }
    }

    // Reads again after a write. The reply to a request sent before it may still show the old state, so it is dropped.
    void reread() {
      m_outdated = m_job.pending();
      refresh();
    }

  private:
    void start() {
      m_job.start(
          [read = m_read](GCancellable*) { return read(); },
          [this](State state) {
            if (std::exchange(m_outdated, false)) {
              start();
              return;
            }
            m_latest = std::move(state);
            m_ready();
          }
      );
    }

    State (*m_read)();
    std::function<void()> m_ready;
    std::optional<State> m_latest;
    bool m_outdated = false;
    ServiceJob m_job;
  };
} // namespace pollen
