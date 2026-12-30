#pragma once

#include <chrono>

namespace pollen::desktop::recovery {
  inline constexpr auto kHeartbeatInterval = std::chrono::seconds(2);
  inline constexpr char kWatchOption[] = "--watch";
  inline constexpr char kPromptOption[] = "--unresponsive";

  inline constexpr int kMonitorFd = 3;
  inline constexpr char kMonitorOption[] = "--diagnostics";

  void watchDesktop(int displayFd, bool withDiagnostics);
} // namespace pollen::desktop::recovery
