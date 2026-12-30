#pragma once

#include <chrono>

namespace pollen::desktop::recovery {
  inline constexpr auto kHeartbeatInterval = std::chrono::seconds(2);
  inline constexpr char kWatchOption[] = "--watch";
  inline constexpr char kPromptOption[] = "--unresponsive";

  void watchDesktop();
} // namespace pollen::desktop::recovery
