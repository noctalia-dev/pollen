#pragma once

#include "core/timer_manager.h"

#include <string>

namespace pollen::desktop::recovery {
  class RunDiagnostics;

  class Heartbeat {
  public:
    ~Heartbeat();
    void start(const std::string& helper, int displayFd, RunDiagnostics& diagnostics);

  private:
    Timer m_timer;
    int m_socket = -1;
  };
} // namespace pollen::desktop::recovery
