#pragma once

#include <cstddef>
#include <deque>
#include <functional>

namespace luciole {
  // Bounds blocking worker passes that run at once; later passes wait for a free worker. Main thread only.
  class BlockingWorkers {
  public:
    // Returns false when its pass is no longer wanted. A started pass calls finished() once its worker returns.
    using Start = std::move_only_function<bool()>;
    using Drop = std::move_only_function<void()>;

    // Following a link can block without end on an unresponsive network or FUSE mount, and cancellation cannot
    // interrupt it. The link passes of every session share these workers, so hung targets hold at most kWorkers of
    // GIO's pool threads.
    static BlockingWorkers& links();
    // Folder probes, apart from the link passes so neither starves the other.
    static BlockingWorkers& probes();

    // Beyond kMaxWaiting passes the oldest is dropped, which calls its onDrop.
    void run(Start start, Drop onDrop = {});
    void finished();

  private:
    static constexpr std::size_t kWorkers = 2;
    static constexpr std::size_t kMaxWaiting = 64;
    struct Pending {
      Start start;
      Drop onDrop;
    };

    void startWaiting();

    std::size_t m_running = 0;
    std::deque<Pending> m_waiting;
  };
} // namespace luciole
