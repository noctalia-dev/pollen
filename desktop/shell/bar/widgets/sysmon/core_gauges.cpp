#include "shell/bar/widgets/sysmon/core_gauges.h"

#include "ui/builders.h"
#include "ui/controls/flex.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
  constexpr float kGap = 1.0F;
} // namespace

namespace shell::sysmon {
  std::unique_ptr<Node> CoreGauges::create(float contentScale) {
    auto row = ui::row({.gap = kGap * contentScale});
    m_row = row.get();
    return row;
  }

  Node* CoreGauges::node() const noexcept { return m_row; }

  void CoreGauges::setUsage(std::vector<double> percent, ColorSpec track) {
    if (percent.size() != m_gauges.size()) {
      m_gauges.clear();
      while (!m_row->children().empty()) {
        m_row->removeChild(m_row->children().front().get());
      }
      m_gauges.reserve(percent.size());
      for (std::size_t i = 0; i < percent.size(); ++i) {
        m_gauges.push_back(
            static_cast<ProgressBar*>(m_row->addChild(ui::progressBar({.track = track, .progress = 0.0F})))
        );
      }
    }
    for (std::size_t i = 0; i < m_gauges.size(); ++i) {
      m_gauges[i]->setProgress(static_cast<float>(std::clamp(percent[i] / 100.0, 0.0, 1.0)));
    }
    m_usage = std::move(percent);
  }

  void CoreGauges::clearUsage() {
    m_usage.clear();
    for (ProgressBar* gauge : m_gauges) {
      gauge->setProgress(0.0F);
    }
  }

  void CoreGauges::setColors(ColorSpec track, const std::function<Color(double)>& fillFor) {
    for (ProgressBar* gauge : m_gauges) {
      gauge->setTrack(track);
    }
    // No usage is cached while the monitor is off.
    for (std::size_t i = 0; i < m_usage.size(); ++i) {
      m_gauges[i]->setFill(fillFor(m_usage[i]));
    }
  }

  float CoreGauges::layout(float contentScale, float depth, bool vertical) {
    const float thickness = std::max(2.0F, std::round(Style::fontSizeBody * contentScale * 0.2F));
    const auto count = static_cast<float>(m_gauges.size());
    const float extent = count * thickness + (count - 1.0F) * kGap * contentScale;
    for (ProgressBar* gauge : m_gauges) {
      gauge->setOrientation(vertical ? ProgressBarOrientation::Horizontal : ProgressBarOrientation::Vertical);
      gauge->setRadius(thickness / 2.0F);
      gauge->setSize(vertical ? depth : thickness, vertical ? thickness : depth);
    }
    m_row->setDirection(vertical ? FlexDirection::Vertical : FlexDirection::Horizontal);
    m_row->setSize(vertical ? depth : extent, vertical ? extent : depth);
    return extent;
  }
} // namespace shell::sysmon
