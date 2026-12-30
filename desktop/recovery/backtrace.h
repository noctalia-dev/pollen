#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace pollen::desktop::recovery {
  struct Crash {
    std::int64_t started;
    std::int64_t exited;
    int pid;
    int signal;
  };

  std::optional<Crash> identifyCrash(std::string_view report);
  std::string extractBacktrace(const Crash& crash, std::string_view journal);

  // One lookup per opened crash report. Closing the viewer also cancels
  // outstanding commands and discards results queued for the main loop.
  class BacktraceLookup {
  public:
    ~BacktraceLookup();
    void request(const Crash& crash, std::function<void(std::string_view)> onReady);

  private:
    std::shared_ptr<std::atomic<bool>> m_cancel = std::make_shared<std::atomic<bool>>(false);
    std::vector<std::jthread> m_workers;
  };
} // namespace pollen::desktop::recovery
