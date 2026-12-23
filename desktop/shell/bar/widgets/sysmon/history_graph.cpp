#include "shell/bar/widgets/sysmon/history_graph.h"

#include "shell/bar/widgets/sysmon/readings.h"
#include "shell/visuals/graph.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <utility>

namespace {
  constexpr float kLineWidth = 0.75F;
  constexpr int kSamples = 30;
  constexpr std::size_t kMinSamples = 4;
} // namespace

namespace shell::sysmon {
  HistoryGraph::HistoryGraph(Readings& readings, std::function<void()> requestRedraw)
      : m_readings(readings), m_requestRedraw(std::move(requestRedraw)) {}

  std::unique_ptr<Node> HistoryGraph::create(float contentScale) {
    auto background = ui::box();
    m_background = background.get();
    auto graph = std::make_unique<Graph>();
    graph->setLineWidth(kLineWidth * contentScale);
    graph->setFillOpacity(0.15F);
    m_graph = static_cast<Graph*>(m_background->addChild(std::move(graph)));
    return background;
  }

  Node* HistoryGraph::node() const noexcept { return m_background; }

  void HistoryGraph::update(Renderer& renderer) {
    if (!m_readings.running()) {
      clear();
      return;
    }

    const auto latestSampleAt = m_readings.sampledAt();
    if (latestSampleAt == m_lastSampleAt && m_filled) {
      return;
    }

    auto values = m_readings.history(kSamples);
    if (values.size() < kMinSamples) {
      return;
    }
    m_graph->setValues(std::move(values));
    m_graph->sync(renderer);
    m_filled = true;
    m_lastSampleAt = latestSampleAt;
    m_scrollProgress = scrollProgress();
    m_graph->setScroll(m_scrollProgress);
    m_requestRedraw();
  }

  void HistoryGraph::clear() {
    if (!m_filled) {
      return;
    }

    m_graph->setValues({});
    m_filled = false;
    m_lastSampleAt = {};
    m_scrollProgress = 1.0F;
    m_requestRedraw();
  }

  void HistoryGraph::syncBackground() {
    RoundedRectStyle style;
    style.fill = colorForRole(ColorRole::SurfaceContainer);
    style.softness = 0.5F;
    m_background->setStyle(style);
    m_background->setStyleRadius(Style::radiusSm);
  }

  void HistoryGraph::setColor(const Color& color) { m_graph->setColor(color); }

  void HistoryGraph::setSize(float width, float height) {
    m_background->setSize(width, height);
    m_graph->setPosition(0.0F, 0.0F);
    m_graph->setSize(width, height);
  }

  void HistoryGraph::tick() {
    if (!scrolling()) {
      m_redrawLimiter.reset();
      return;
    }
    if (!m_redrawLimiter.shouldStep(m_requestRedraw)) {
      return;
    }
    m_scrollProgress = scrollProgress();
    m_graph->setScroll(m_scrollProgress);
    if (scrolling()) {
      m_requestRedraw();
    } else {
      m_redrawLimiter.reset();
    }
  }

  float HistoryGraph::scrollProgress() const {
    if (m_lastSampleAt == std::chrono::steady_clock::time_point{}) {
      return 1.0F;
    }

    const auto interval = m_readings.sampleInterval();
    if (interval.count() <= 0) {
      return 1.0F;
    }

    const auto elapsed = std::chrono::steady_clock::now() - m_lastSampleAt;
    const auto clamped = std::clamp(elapsed, std::chrono::steady_clock::duration::zero(), interval);
    return std::chrono::duration<float>(clamped).count() / std::chrono::duration<float>(interval).count();
  }
} // namespace shell::sysmon
