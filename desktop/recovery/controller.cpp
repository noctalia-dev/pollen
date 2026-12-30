#include "recovery/controller.h"

#include "core/log.h"
#include "pollen_recovery.h"
#include "recovery/environment.h"
#include "recovery/report.h"

#include <cstdlib>
#include <exception>
#include <unistd.h>
#include <utility>

namespace pollen::desktop::recovery {
  namespace {
    constexpr Logger kLog("recovery");

    std::string startRun() {
      auto run = logRun(takeSessionVariable("LOG_RUN"), ::getpid());
      initLogFile(run);
      return run;
    }
  } // namespace

  RecoveryController::RecoveryController()
      : m_runId(startRun()), m_skipPlugins(takeSkipPlugins() && !m_runId.empty()),
        m_helper(takeSessionVariable("RECOVERY")), m_diagnostics(m_runId, m_skipPlugins) {}

  void RecoveryController::listenForRestart(std::function<void()> requestShutdown) {
    if (m_runId.empty()) {
      return;
    }
    try {
      m_listener.emplace([this, shutdown = std::move(requestShutdown)] {
        m_restartRequested = true;
        shutdown();
      });
    } catch (const std::exception& e) {
      kLog.warn("Manual Desktop restart unavailable: {}", e.what());
    }
  }

  void RecoveryController::startMonitoring(int displayFd) {
    if (!m_runId.empty() && !m_helper.empty()) {
      m_heartbeat.emplace().start(m_helper, displayFd, m_diagnostics);
    }
  }

  void RecoveryController::stopMonitoring() {
    m_heartbeat.reset();
    m_listener.reset();
  }

  int RecoveryController::finish(int status) {
    // A failure takes precedence over a pending restart. The session will
    // collect the diagnostics after this process exits.
    if (status != EXIT_SUCCESS) {
      return status;
    }
    m_diagnostics.discard();
    return m_restartRequested ? POLLEN_RESTART_DESKTOP : EXIT_SUCCESS;
  }
} // namespace pollen::desktop::recovery
