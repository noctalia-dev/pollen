#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace pollen::desktop::recovery {
  enum class Activity : std::uint8_t {
    Unknown,
    Startup,
    Deferred,
    WaylandDispatch,
    WaylandFlush,
    PreparePoll,
    Poll,
    WaylandRead,
    DispatchSource,
    FrameWork,
    Render,
    Shutdown
  };

  struct RunSnapshot;

  // Only the main thread updates the activity. The recorder reads it after Desktop exits.
  class RunDiagnostics {
  public:
    RunDiagnostics(std::string_view run, bool skipPlugins);
    ~RunDiagnostics();
    RunDiagnostics(const RunDiagnostics&) = delete;
    RunDiagnostics& operator=(const RunDiagnostics&) = delete;

    void enter(Activity activity);
    void discard();
    [[nodiscard]] int takeMonitorFd() { return std::exchange(m_fd, -1); }

  private:
    RunSnapshot* m_snapshot = nullptr;
    int m_fd = -1;
    std::string m_path;
  };

  void markUnresponsive(int fd, std::chrono::seconds elapsed);
  std::string takeDiagnostics(std::string_view run, int status);
} // namespace pollen::desktop::recovery
