#pragma once

#include "core/log.h"
#include "pollen-desktop-ipc/client.h"

#include <chrono>
#include <gio/gio.h>
#include <thread>
#include <utility>

namespace pollen {
  // Run inside ServiceJob. Desktop returns Loading while its HTTP request is in flight.
  template <typename Reply> Reply pollDesktop(GCancellable* cancel, auto query) {
    using Clock = std::chrono::steady_clock;
    const auto socket = desktop::ipc::socketPath();
    const auto deadline = Clock::now() + std::chrono::seconds(30);
    while (!g_cancellable_is_cancelled(cancel) && Clock::now() < deadline) {
      auto result = query(socket, Clock::now() + std::chrono::milliseconds(500));
      if (!result) {
        logWarn("Community request failed: {}", result.error());
        return {};
      }
      if (result->state != desktop::ipc::community::State::Loading) {
        return std::move(*result);
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return {};
  }
} // namespace pollen
