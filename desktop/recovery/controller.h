#pragma once

#include "recovery/diagnostics.h"
#include "recovery/heartbeat.h"
#include "recovery/restart.h"

#include <functional>
#include <optional>
#include <string>

namespace pollen::desktop::recovery {
  // One Desktop process, from before plugin startup through application teardown.
  class RecoveryController {
  public:
    RecoveryController();

    [[nodiscard]] bool skipPlugins() const { return m_skipPlugins; }

    void listenForRestart(std::function<void()> requestShutdown);
    [[nodiscard]] PollSource* restartSource() { return m_listener ? &*m_listener : nullptr; }
    void startMonitoring(int displayFd);
    [[nodiscard]] RunDiagnostics& diagnostics() { return m_diagnostics; }
    void stopMonitoring();
    [[nodiscard]] int finish(int status);

  private:
    const std::string m_runId;
    const bool m_skipPlugins;
    const std::string m_helper;
    RunDiagnostics m_diagnostics;
    std::optional<RestartListener> m_listener;
    std::optional<Heartbeat> m_heartbeat;
    bool m_restartRequested = false;
  };
} // namespace pollen::desktop::recovery
