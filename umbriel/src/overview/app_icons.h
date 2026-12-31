#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <string>

struct wl_event_loop;
struct wl_event_source;
struct wlr_buffer;
struct _cairo_surface;

namespace umbriel {
  class View;

  class AppIcons {
  public:
    // `loaded` runs after requested icons arrive or turn out to be unavailable.
    AppIcons(wl_event_loop* loop, std::function<void()> loaded);
    ~AppIcons();
    AppIcons(const AppIcons&) = delete;
    AppIcons& operator=(const AppIcons&) = delete;

    // Borrowed until the next lookup. A scene buffer takes its own lock.
    wlr_buffer* get(View& view, int size, bool colorize);

  private:
    using Clock = std::chrono::steady_clock;
    struct Entry {
      std::string app;
      std::string name;
      uint64_t serial;
      int size;
      std::array<float, 4> tint;
      Clock::time_point lastUsed;
      // Set for icons from the helper, whose theme can change without notice.
      Clock::time_point requested = Clock::time_point::max();
      wlr_buffer* buffer = nullptr;
      bool pending = false; // In m_queue or m_batch, so it must stay in m_entries.
      ~Entry();
    };
    enum class Read : std::uint8_t { Blocked, Partial, Finished, Ended };
    void request(Entry& entry);
    void schedule();
    void start();
    [[nodiscard]] bool launch();
    static int onReadable(int fd, uint32_t mask, void* data);
    Read readReply();
    void finishIcon(bool complete);
    void stopReading();
    wl_event_loop* m_loop;
    std::function<void()> m_loaded;
    std::list<Entry> m_entries;
    std::deque<Entry*> m_queue; // Waiting for the next helper.
    std::deque<Entry*> m_batch; // Requested from the running helper, in reply order.
    wl_event_source* m_idle = nullptr;
    wl_event_source* m_source = nullptr;
    int m_pipe = -1;
    _cairo_surface* m_surface = nullptr;
    size_t m_received = 0;
    bool m_warnedMissing = false;
  };
} // namespace umbriel
