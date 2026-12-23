#pragma once

#include "core/frame_rate_limiter.h"

#include <chrono>
#include <functional>
#include <memory>

struct Color;
class Box;
class Graph;
class Node;
class Renderer;

namespace shell::sysmon {
  class Readings;

  // The recent samples as a line that scrolls left until the next sample arrives.
  class HistoryGraph {
  public:
    HistoryGraph(Readings& readings, std::function<void()> requestRedraw);

    std::unique_ptr<Node> create(float contentScale);
    Node* node() const noexcept;

    // Shows the newest samples, or nothing while the monitor is off.
    void update(Renderer& renderer);
    void syncBackground();
    void setColor(const Color& color);
    void setSize(float width, float height);
    bool scrolling() const noexcept { return m_scrollProgress < 1.0F; }
    void tick();

  private:
    void clear();
    float scrollProgress() const;

    Readings& m_readings;
    std::function<void()> m_requestRedraw;
    Box* m_background = nullptr;
    Graph* m_graph = nullptr;
    bool m_filled = false;
    std::chrono::steady_clock::time_point m_lastSampleAt;
    float m_scrollProgress = 1.0F;
    FrameRateLimiter m_redrawLimiter{std::chrono::milliseconds{200}};
  };
} // namespace shell::sysmon
