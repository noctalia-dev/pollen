#pragma once

#include "ui/palette.h"

#include <functional>
#include <memory>
#include <vector>

class Flex;
class Node;
class ProgressBar;

namespace shell::sysmon {
  // One gauge per core (show_cpu_cores). The row repopulates whenever the sampler's core
  // count changes, because an entry's position is not its core id.
  class CoreGauges {
  public:
    std::unique_ptr<Node> create(float contentScale);
    Node* node() const noexcept;
    bool empty() const noexcept { return m_gauges.empty(); }

    // New gauges stay uncolored until setColors().
    void setUsage(std::vector<double> percent);
    void clearUsage();
    // Fills read the cached per-core values so a palette change recolors immediately instead of
    // waiting for the next 1s sample tick.
    void setColors(ColorSpec track, const std::function<Color(double)>& fillFor);
    // `depth` is each gauge's length across the bar. Returns the row's extent along the bar.
    float layout(float contentScale, float depth, bool vertical);

  private:
    Flex* m_row = nullptr;
    std::vector<ProgressBar*> m_gauges;
    std::vector<double> m_usage;
  };
} // namespace shell::sysmon
