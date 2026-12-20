#include "shell/control_center/tabs/system_tab.h"

#include "i18n/i18n.h"
#include "shell/panel/panel_manager.h"
#include "shell/visuals/graph.h"
#include "system/distro_info.h"
#include "system/format_units.h"
#include "system/hardware_info.h"
#include "system/system_monitor_service.h"
#include "time/time_format.h"
#include "ui/builders.h"

#include <algorithm>
#include <format>
#include <vector>

using namespace control_center;

namespace {

  constexpr float kGraphLineWidth = Style::borderWidth * 1.3F;
  constexpr float kGraphFillOpacity = 0.15F;
  constexpr double kNetMinScaleBps = 10000.0;
  constexpr std::size_t kMaxDiskRows = 4;

  // Graph cards run tighter than the default section card so the plot fills more of the card,
  // but the title gets a touch more breathing room above it.
  constexpr float kGraphCardPadTop = Style::spaceSm;
  constexpr float kGraphCardPadV = Style::spaceXs;
  constexpr float kGraphCardPadH = Style::spaceMd;

  // Section card style with reduced padding, shared by the four graph cards.
  void applyGraphCardStyle(Flex& section, float scale, float opacity) {
    control_center::applySectionCardStyle(section, scale, opacity);
    section.setGap(Style::spaceXs * scale);
    section.setPadding(
        kGraphCardPadTop * scale, kGraphCardPadH * scale, kGraphCardPadV * scale, kGraphCardPadH * scale
    );
  }

  Flex* makeHeaderRow(Flex& parent, const std::string& title, float scale) {
    Flex* ptr = nullptr;
    auto row = ui::row(
        {.out = &ptr, .align = FlexAlign::Center, .gap = Style::spaceSm * scale},
        ui::label({
            .text = title,
            .fontSize = Style::fontSizeTitle * scale,
            .fontWeight = FontWeight::Bold,
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .flexGrow = 1.0F,
        })
    );
    parent.addChild(std::move(row));
    return ptr;
  }

  Flex* makeIconLabel(Flex& parent, const char* glyphName, float scale, Glyph** outIcon = nullptr) {
    Flex* ptr = nullptr;
    auto group = ui::row(
        {.out = &ptr, .align = FlexAlign::Center, .gap = Style::spaceXs * scale},
        ui::glyph({
            .out = outIcon,
            .glyph = glyphName,
            .glyphSize = Style::fontSizeBody * scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        })
    );
    parent.addChild(std::move(group));
    return ptr;
  }

  Label* makeValueLabel(Flex& parent, float scale) {
    Label* ptr = nullptr;
    parent.addChild(
        ui::label({
            .out = &ptr,
            .fontSize = Style::fontSizeBody * scale,
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        })
    );
    return ptr;
  }

  Graph* addGraph(Flex& parent) {
    auto graph = std::make_unique<Graph>();
    graph->setFillOpacity(kGraphFillOpacity);
    auto* ptr = graph.get();
    parent.addChild(std::move(graph));
    return ptr;
  }

  std::string formatMemoryUsedTotal(const SystemStats& stats) {
    if (stats.ramTotalMb == 0) {
      return memoryTotalLabel();
    }
    return FormatUnits::formatBinaryMibUsageAsGib(stats.ramUsedMb, stats.ramTotalMb);
  }

  std::string formatGpuVramUsed(const SystemStats& stats) {
    if (!stats.gpuVramUsedBytes.has_value()) {
      return "--";
    }
    return FormatUnits::formatBinaryBytesAsGib(*stats.gpuVramUsedBytes);
  }

  int graphSamples(const SystemMonitorService& monitor) {
    const auto interval = monitor.historySampleInterval();
    if (interval <= std::chrono::steady_clock::duration::zero()) {
      return SystemMonitorService::kHistorySize;
    }
    return std::clamp(static_cast<int>(std::chrono::seconds(60) / interval), 4, SystemMonitorService::kHistorySize);
  }
} // namespace

SystemTab::SystemTab(SystemMonitorService* monitor) : m_monitor(monitor) {}

SystemTab::~SystemTab() { retainStats(false); }

std::unique_ptr<Flex> SystemTab::create() {
  const float sc = contentScale();

  auto tab = ui::column({
      .out = &m_root,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * sc,
  });

  tab->addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = scaled(Style::spaceMd), .padding = scaled(Style::spaceSm)},
          ui::glyph({.glyph = "device-desktop", .glyphSize = scaled(kActionGlyphSize)}),
          ui::label(
              {.text = std::format("{}@{}", sessionUserName(), hostName()),
               .fontSize = scaled(Style::fontSizeTitle),
               .fontWeight = FontWeight::Bold,
               .maxWidth = scaled(Style::fontSizeTitle * 16),
               .maxLines = 1}
          ),
          ui::label(
              {.text = distroLabel(),
               .fontSize = scaled(Style::fontSizeBody),
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 1,
               .configure = [](Label& label) { label.setTooltip(kernelLabel()); }}
          ),
          ui::label(
              {.text = compositorLabel(),
               .fontSize = scaled(Style::fontSizeBody),
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 1,
               .flexGrow = 1.0F}
          ),
          ui::glyph({.glyph = "clock", .glyphSize = scaled(Style::baseGlyphSize)}),
          ui::label({.out = &m_uptime, .fontSize = scaled(Style::fontSizeBody)})
      )
  );

  // Row 1: CPU, Memory
  {
    auto row = ui::row({
        .align = FlexAlign::Stretch,
        .gap = Style::spaceMd * sc,
        .flexGrow = 1.0F,
    });

    // CPU card
    {
      auto card = ui::column({
          .out = &m_cpuCard,
          .flexGrow = 1.0F,
          .configure = [sc, opacity = panelCardOpacity()](Flex& section) { applyGraphCardStyle(section, sc, opacity); },
      });

      auto* legend = makeHeaderRow(*card, i18n::tr("control-center.system.titles.cpu"), sc);
      m_cpuGraph = addGraph(*card);
      auto* cpuPctGroup = makeIconLabel(*legend, "cpu-usage", sc, &m_cpuPctIcon);
      m_cpuPctLabel = makeValueLabel(*cpuPctGroup, sc);
      auto* cpuTempGroup = makeIconLabel(*legend, "cpu-temperature", sc, &m_cpuTempIcon);
      m_cpuTempLabel = makeValueLabel(*cpuTempGroup, sc);

      row->addChild(std::move(card));
    }

    // Memory card
    {
      auto card = ui::column({
          .out = &m_ramCard,
          .flexGrow = 1.0F,
          .configure = [sc, opacity = panelCardOpacity()](Flex& section) { applyGraphCardStyle(section, sc, opacity); },
      });

      auto* legend = makeHeaderRow(*card, i18n::tr("control-center.system.titles.memory"), sc);
      m_ramGraph = addGraph(*card);
      auto* ramGroup = makeIconLabel(*legend, "memory", sc, &m_ramIcon);
      m_ramLabel = makeValueLabel(*ramGroup, sc);

      row->addChild(std::move(card));
    }

    tab->addChild(std::move(row));
  }

  // Row 2: GPU, Network
  {
    auto row = ui::row({
        .align = FlexAlign::Stretch,
        .gap = Style::spaceMd * sc,
        .flexGrow = 1.0F,
    });

    // GPU card
    {
      auto card = ui::column({
          .out = &m_gpuCard,
          .flexGrow = 1.0F,
          .configure = [sc, opacity = panelCardOpacity()](Flex& section) { applyGraphCardStyle(section, sc, opacity); },
      });

      auto* legend = makeHeaderRow(*card, i18n::tr("control-center.system.titles.gpu"), sc);
      m_gpuGraph = addGraph(*card);
      m_gpuGraph->setVisible(false);
      card->addChild(
          ui::label(
              {.out = &m_gpuEmpty,
               .text = i18n::tr("control-center.system.gpu-unavailable"),
               .fontSize = scaled(Style::fontSizeBody),
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
          )
      );
      m_gpuUsageGroup = makeIconLabel(*legend, "gpu-usage", sc, &m_gpuUsageIcon);
      m_gpuUsageLabel = makeValueLabel(*m_gpuUsageGroup, sc);
      m_gpuUsageGroup->setVisible(false);
      m_gpuVramGroup = makeIconLabel(*legend, "memory", sc, &m_gpuVramIcon);
      m_gpuVramLabel = makeValueLabel(*m_gpuVramGroup, sc);
      m_gpuVramGroup->setVisible(false);
      m_gpuTempGroup = makeIconLabel(*legend, "temperature", sc, &m_gpuTempIcon);
      m_gpuTempLabel = makeValueLabel(*m_gpuTempGroup, sc);
      m_gpuTempGroup->setVisible(false);

      row->addChild(std::move(card));
    }

    // Network card
    {
      auto card = ui::column({
          .out = &m_netCard,
          .flexGrow = 1.0F,
          .configure = [sc, opacity = panelCardOpacity()](Flex& section) { applyGraphCardStyle(section, sc, opacity); },
      });

      auto* legend = makeHeaderRow(*card, i18n::tr("control-center.system.titles.network"), sc);
      m_netGraph = addGraph(*card);
      auto* rxGroup = makeIconLabel(*legend, "download-speed", sc, &m_rxIcon);
      m_rxLabel = makeValueLabel(*rxGroup, sc);
      auto* txGroup = makeIconLabel(*legend, "upload-speed", sc, &m_txIcon);
      m_txLabel = makeValueLabel(*txGroup, sc);

      row->addChild(std::move(card));
    }

    tab->addChild(std::move(row));
  }

  auto mounts = physicalDiskMountPoints();
  if (mounts.size() > kMaxDiskRows) {
    mounts.resize(kMaxDiskRows);
  }
  if (!mounts.empty()) {
    tab->addChild(ui::separator({}));
  }
  const float mountWidth = scaled(Style::fontSizeBody * 8);
  for (const auto& path : mounts) {
    auto& disk = m_disks.emplace_back(Disk{path});
    tab->addChild(
        ui::row(
            {.align = FlexAlign::Center, .gap = scaled(Style::spaceMd), .paddingH = scaled(Style::spaceSm)},
            ui::glyph({.glyph = "storage", .glyphSize = scaled(Style::baseGlyphSize)}),
            ui::label(
                {.text = path == "/" ? i18n::tr("control-center.system.storage") : path,
                 .fontSize = scaled(Style::fontSizeBody),
                 .fontWeight = FontWeight::SemiBold,
                 .minWidth = mountWidth,
                 .maxWidth = mountWidth,
                 .maxLines = 1,
                 .ellipsize = TextEllipsize::Start,
                 .configure = [&path](Label& label) { label.setTooltip(path); }}
            ),
            ui::progressBar(
                {.out = &disk.bar,
                 .fill = colorSpecFromRole(ColorRole::Primary),
                 .track = colorSpecFromRole(ColorRole::OnSurface, 0.2F),
                 .radius = scaled(Style::spaceSm) * 0.5F,
                 .progress = 0,
                 .height = scaled(Style::spaceSm),
                 .flexGrow = 1.0F}
            ),
            ui::label(
                {.out = &disk.usage,
                 .fontSize = scaled(Style::fontSizeBody),
                 .minWidth = scaled(Style::fontSizeBody * 11),
                 .textAlign = TextAlign::End}
            )
        )
    );
  }

  return tab;
}

void SystemTab::setActive(bool active) {
  m_active = active;
  retainStats(active);
  if (!active) {
    m_redrawLimiter.reset();
  }
}

// The control center is built once at startup and lives for the whole session, so retaining for
// the tab's lifetime would sample CPU temperature and the GPU forever, for every user, whether or
// not this tab is ever opened. Polling a GPU keeps a discrete card at D0.
void SystemTab::retainStats(bool retain) {
  if (m_monitor == nullptr || retain == m_statsRetained) {
    return;
  }
  m_statsRetained = retain;
  for (const auto& disk : m_disks) {
    if (retain) {
      m_monitor->retainDiskPath(disk.path);
    } else {
      m_monitor->releaseDiskPath(disk.path);
    }
  }

  if (retain) {
    m_monitor->retainCpuTemp();
    m_monitor->retainGpuTemp();
    m_monitor->retainGpuUsage();
    m_monitor->retainGpuVram();
    return;
  }
  m_monitor->releaseCpuTemp();
  m_monitor->releaseGpuTemp();
  m_monitor->releaseGpuUsage();
  m_monitor->releaseGpuVram();
}

void SystemTab::onClose() {
  m_root = nullptr;
  m_cpuGraph = nullptr;
  m_ramGraph = nullptr;
  m_gpuGraph = nullptr;
  m_netGraph = nullptr;
  m_cpuCard = nullptr;
  m_ramCard = nullptr;
  m_gpuCard = nullptr;
  m_netCard = nullptr;
  m_cpuPctIcon = nullptr;
  m_cpuPctLabel = nullptr;
  m_cpuTempIcon = nullptr;
  m_cpuTempLabel = nullptr;
  m_gpuTempGroup = nullptr;
  m_gpuTempIcon = nullptr;
  m_gpuTempLabel = nullptr;
  m_gpuUsageGroup = nullptr;
  m_gpuUsageIcon = nullptr;
  m_gpuUsageLabel = nullptr;
  m_gpuVramGroup = nullptr;
  m_gpuVramIcon = nullptr;
  m_gpuVramLabel = nullptr;
  m_ramIcon = nullptr;
  m_ramLabel = nullptr;
  m_rxIcon = nullptr;
  m_rxLabel = nullptr;
  m_txIcon = nullptr;
  m_txLabel = nullptr;
  m_uptime = nullptr;
  m_gpuEmpty = nullptr;
  m_disks.clear();
  m_graphInitialized = false;
  m_gpuVisible = false;
  m_lastSampleAt = {};
  m_scrollProgress = 1.0F;
  m_cpuTempMin = 30.0;
  m_cpuTempMax = 80.0;
  m_gpuTempMin = 30.0;
  m_gpuTempMax = 80.0;
  m_netPeak = 0.0;
}

void SystemTab::onFrameTick(float deltaMs, Renderer& /*renderer*/) {
  (void)deltaMs;

  if (!m_active || m_monitor == nullptr || !m_monitor->isRunning()) {
    m_redrawLimiter.reset();
    return;
  }

  if (!m_redrawLimiter.shouldStep([] { PanelManager::instance().requestRedraw(); })) {
    return;
  }

  const auto latestSampleAt = m_monitor->latest().sampledAt;
  if (latestSampleAt != std::chrono::steady_clock::time_point{} && latestSampleAt != m_lastSampleAt) {
    PanelManager::instance().requestUpdateOnly();
  }

  m_scrollProgress = scrollProgressForSample(m_lastSampleAt);

  if (m_cpuGraph != nullptr) {
    m_cpuGraph->setScroll(m_scrollProgress);
  }
  if (m_ramGraph != nullptr) {
    m_ramGraph->setScroll(m_scrollProgress);
  }
  if (m_gpuGraph != nullptr) {
    m_gpuGraph->setScroll(m_scrollProgress);
  }
  if (m_netGraph != nullptr) {
    m_netGraph->setScroll(m_scrollProgress);
  }

  PanelManager::instance().requestRedraw();
}

void SystemTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_root == nullptr) {
    return;
  }

  const float sc = contentScale();

  m_root->setSize(contentWidth, bodyHeight);
  m_root->layout(renderer);

  const float cardPadH = kGraphCardPadH * sc * 2.0F;

  auto sizeGraph = [&](Graph* g, Flex* card) {
    if (g == nullptr || card == nullptr || !card->visible()) {
      return;
    }
    const float graphW = std::max(0.0F, card->width() - cardPadH);
    const float graphH = std::max(0.0F, card->height() - g->y() - kGraphCardPadV * sc);
    g->setSize(graphW, graphH);
    g->setLineWidth(kGraphLineWidth * sc);
  };

  sizeGraph(m_cpuGraph, m_cpuCard);
  sizeGraph(m_ramGraph, m_ramCard);
  if (m_gpuVisible) {
    sizeGraph(m_gpuGraph, m_gpuCard);
  }
  sizeGraph(m_netGraph, m_netCard);

  m_root->layout(renderer);
}

void SystemTab::doUpdate(Renderer& renderer) {
  if (!m_active || m_monitor == nullptr) {
    return;
  }

  const bool monitorRunning = m_monitor->isRunning();

  if (m_cpuGraph != nullptr) {
    m_cpuGraph->setColor(colorSpecFromRole(ColorRole::Primary));
    m_cpuGraph->setColor2(colorSpecFromRole(ColorRole::Error));
  }
  if (m_cpuPctIcon != nullptr) {
    m_cpuPctIcon->setColor(colorSpecFromRole(ColorRole::Primary));
  }
  if (m_cpuPctLabel != nullptr) {
    m_cpuPctLabel->setColor(colorSpecFromRole(ColorRole::Primary));
  }
  if (m_cpuTempIcon != nullptr) {
    m_cpuTempIcon->setColor(colorSpecFromRole(ColorRole::Error));
  }
  if (m_cpuTempLabel != nullptr) {
    m_cpuTempLabel->setColor(colorSpecFromRole(ColorRole::Error));
  }

  if (m_ramGraph != nullptr) {
    m_ramGraph->setColor(colorSpecFromRole(ColorRole::Secondary));
  }
  if (m_ramIcon != nullptr) {
    m_ramIcon->setColor(colorSpecFromRole(ColorRole::Secondary));
  }
  if (m_ramLabel != nullptr) {
    m_ramLabel->setColor(colorSpecFromRole(ColorRole::Secondary));
  }

  if (m_gpuGraph != nullptr) {
    m_gpuGraph->setColor(colorSpecFromRole(ColorRole::Primary));
    m_gpuGraph->setColor2(colorSpecFromRole(ColorRole::Secondary));
    m_gpuGraph->setColor3(colorSpecFromRole(ColorRole::Error));
  }
  if (m_gpuUsageIcon != nullptr) {
    m_gpuUsageIcon->setColor(colorSpecFromRole(ColorRole::Primary));
  }
  if (m_gpuUsageLabel != nullptr) {
    m_gpuUsageLabel->setColor(colorSpecFromRole(ColorRole::Primary));
  }
  if (m_gpuVramIcon != nullptr) {
    m_gpuVramIcon->setColor(colorSpecFromRole(ColorRole::Secondary));
  }
  if (m_gpuVramLabel != nullptr) {
    m_gpuVramLabel->setColor(colorSpecFromRole(ColorRole::Secondary));
  }
  if (m_gpuTempIcon != nullptr) {
    m_gpuTempIcon->setColor(colorSpecFromRole(ColorRole::Error));
  }
  if (m_gpuTempLabel != nullptr) {
    m_gpuTempLabel->setColor(colorSpecFromRole(ColorRole::Error));
  }

  if (m_netGraph != nullptr) {
    m_netGraph->setColor(colorSpecFromRole(ColorRole::Tertiary));
    m_netGraph->setColor2(colorSpecFromRole(ColorRole::Secondary));
  }
  if (m_rxIcon != nullptr) {
    m_rxIcon->setColor(colorSpecFromRole(ColorRole::Tertiary));
  }
  if (m_rxLabel != nullptr) {
    m_rxLabel->setColor(colorSpecFromRole(ColorRole::Tertiary));
  }
  if (m_txIcon != nullptr) {
    m_txIcon->setColor(colorSpecFromRole(ColorRole::Secondary));
  }
  if (m_txLabel != nullptr) {
    m_txLabel->setColor(colorSpecFromRole(ColorRole::Secondary));
  }

  if (monitorRunning) {
    updateGraphs(renderer);
  } else {
    auto clearGraph = [&renderer](Graph* g) {
      if (g != nullptr) {
        g->setValues({});
        g->setValues2({});
        g->setValues3({});
        g->sync(renderer);
      }
    };
    clearGraph(m_cpuGraph);
    clearGraph(m_ramGraph);
    clearGraph(m_gpuGraph);
    clearGraph(m_netGraph);
    m_graphInitialized = false;
    m_lastSampleAt = {};
    m_scrollProgress = 1.0F;
  }
  syncLabels();
}

void SystemTab::updateGraphs(Renderer& renderer) {
  if (m_monitor == nullptr || !m_monitor->isRunning()) {
    return;
  }

  const auto hist = m_monitor->history(graphSamples(*m_monitor));
  if (hist.size() < 4) {
    return;
  }

  const auto latestSampleAt = hist.back().sampledAt;
  const bool newData = latestSampleAt != m_lastSampleAt;
  if (!newData && m_graphInitialized) {
    return;
  }

  const auto n = hist.size();

  // CPU: usage (primary) + CPU temp (secondary)
  if (m_cpuGraph != nullptr) {
    std::vector<float> usage(n);
    std::vector<float> cpuTemp(n);
    for (std::size_t i = 0; i < n; ++i) {
      const auto& s = hist[i];
      usage[i] = static_cast<float>(std::clamp(s.cpuUsagePercent / 100.0, 0.0, 1.0));

      if (s.cpuTempC.has_value()) {
        const double t = *s.cpuTempC;
        m_cpuTempMin = std::min(m_cpuTempMin, t);
        m_cpuTempMax = std::max(m_cpuTempMax, t);
        const double range = m_cpuTempMax - m_cpuTempMin;
        cpuTemp[i] = range > 0.0 ? static_cast<float>(std::clamp((t - m_cpuTempMin) / range, 0.0, 1.0)) : 0.5F;
      }
    }
    m_cpuGraph->setValues(std::move(usage));
    m_cpuGraph->setValues2(std::move(cpuTemp));
    m_cpuGraph->sync(renderer);
  }

  // Memory
  if (m_ramGraph != nullptr) {
    std::vector<float> ram(n);
    for (std::size_t i = 0; i < n; ++i) {
      ram[i] = static_cast<float>(std::clamp(hist[i].ramUsagePercent / 100.0, 0.0, 1.0));
    }
    m_ramGraph->setValues(std::move(ram));
    m_ramGraph->sync(renderer);
  }

  // GPU: usage (primary) + VRAM (secondary) + temperature (tertiary)
  if (m_gpuGraph != nullptr) {
    bool hasGpuUsage = false;
    bool hasGpuTemp = false;
    bool hasGpuVram = false;
    std::vector<float> gpuUsage(n);
    std::vector<float> gpuVram(n);
    std::vector<float> gpuTemp(n);
    for (std::size_t i = 0; i < n; ++i) {
      const auto& s = hist[i];
      if (s.gpuUsagePercent.has_value()) {
        hasGpuUsage = true;
        gpuUsage[i] = static_cast<float>(std::clamp(*s.gpuUsagePercent / 100.0, 0.0, 1.0));
      }
      if (s.gpuVramUsedBytes.has_value() && s.gpuVramTotalBytes.has_value() && *s.gpuVramTotalBytes > 0) {
        hasGpuVram = true;
        gpuVram[i] = static_cast<float>(
            std::clamp(static_cast<double>(*s.gpuVramUsedBytes) / static_cast<double>(*s.gpuVramTotalBytes), 0.0, 1.0)
        );
      }
      if (s.gpuTempC.has_value()) {
        hasGpuTemp = true;
        const double t = *s.gpuTempC;
        m_gpuTempMin = std::min(m_gpuTempMin, t);
        m_gpuTempMax = std::max(m_gpuTempMax, t);
        const double range = m_gpuTempMax - m_gpuTempMin;
        gpuTemp[i] = range > 0.0 ? static_cast<float>(std::clamp((t - m_gpuTempMin) / range, 0.0, 1.0)) : 0.5F;
      }
    }
    m_gpuGraph->setValues(hasGpuUsage ? std::move(gpuUsage) : std::vector<float>{});
    m_gpuGraph->setValues2(hasGpuVram ? std::move(gpuVram) : std::vector<float>{});
    m_gpuGraph->setValues3(hasGpuTemp ? std::move(gpuTemp) : std::vector<float>{});
    m_gpuGraph->sync(renderer);
    const bool hasGpuData = hasGpuUsage || hasGpuVram || hasGpuTemp;
    if (hasGpuData != m_gpuVisible) {
      m_gpuVisible = hasGpuData;
      updateGpuVisibility();
    }
  }

  // Network
  if (m_netGraph != nullptr) {
    double maxVal = kNetMinScaleBps;
    for (std::size_t i = 0; i < n; ++i) {
      const auto& s = hist[i];
      maxVal = std::max({maxVal, s.netRxBytesPerSec, s.netTxBytesPerSec});
    }
    m_netPeak = maxVal;

    std::vector<float> rx(n);
    std::vector<float> tx(n);
    for (std::size_t i = 0; i < n; ++i) {
      const auto& s = hist[i];
      rx[i] = static_cast<float>(std::clamp(s.netRxBytesPerSec / m_netPeak, 0.0, 1.0));
      tx[i] = static_cast<float>(std::clamp(s.netTxBytesPerSec / m_netPeak, 0.0, 1.0));
    }
    m_netGraph->setValues(std::move(rx));
    m_netGraph->setValues2(std::move(tx));
    m_netGraph->sync(renderer);
  }

  m_graphInitialized = true;
  m_lastSampleAt = latestSampleAt;
  m_scrollProgress = scrollProgressForSample(m_lastSampleAt);

  if (m_cpuGraph != nullptr) {
    m_cpuGraph->setScroll(m_scrollProgress);
  }
  if (m_ramGraph != nullptr) {
    m_ramGraph->setScroll(m_scrollProgress);
  }
  if (m_gpuGraph != nullptr) {
    m_gpuGraph->setScroll(m_scrollProgress);
  }
  if (m_netGraph != nullptr) {
    m_netGraph->setScroll(m_scrollProgress);
  }

  PanelManager::instance().requestLayout();
  if (m_scrollProgress < 1.0F) {
    PanelManager::instance().requestRedraw();
  }
}

void SystemTab::updateGpuVisibility() {
  if (m_gpuCard != nullptr) {
    m_gpuEmpty->setVisible(!m_gpuVisible);
    m_gpuGraph->setVisible(m_gpuVisible);
  }
  PanelManager::instance().requestLayout();
}

void SystemTab::syncLabels() {
  if (m_monitor == nullptr || !m_monitor->isRunning()) {
    if (m_cpuPctLabel != nullptr) {
      m_cpuPctLabel->setText("--");
    }
    if (m_cpuTempLabel != nullptr) {
      m_cpuTempLabel->setText("--");
    }
    if (m_gpuTempLabel != nullptr) {
      m_gpuTempLabel->setText("--");
    }
    if (m_gpuUsageLabel != nullptr) {
      m_gpuUsageLabel->setText("--");
    }
    if (m_gpuVramLabel != nullptr) {
      m_gpuVramLabel->setText("--");
    }
    if (m_ramLabel != nullptr) {
      m_ramLabel->setText("--");
    }
    if (m_rxLabel != nullptr) {
      m_rxLabel->setText("--");
    }
    if (m_txLabel != nullptr) {
      m_txLabel->setText("--");
    }
    return;
  }

  const auto stats = m_monitor->latest();

  if (m_cpuPctLabel != nullptr) {
    m_cpuPctLabel->setText(std::format("{:.0F}%", stats.cpuUsagePercent));
  }
  if (m_cpuTempLabel != nullptr) {
    if (stats.cpuTempC.has_value()) {
      m_cpuTempLabel->setText(std::format("{:.0F}°C", *stats.cpuTempC));
    } else {
      m_cpuTempLabel->setText("--");
    }
  }
  if (m_gpuTempGroup != nullptr) {
    const bool hasTempData = stats.gpuTempC.has_value();
    m_gpuTempGroup->setVisible(hasTempData);
    if (hasTempData && m_gpuTempLabel != nullptr) {
      m_gpuTempLabel->setText(std::format("{:.0F}°C", *stats.gpuTempC));
    }
  }
  if (m_gpuUsageGroup != nullptr) {
    const bool hasUsageData = stats.gpuUsagePercent.has_value();
    m_gpuUsageGroup->setVisible(hasUsageData);
    if (hasUsageData && m_gpuUsageLabel != nullptr) {
      m_gpuUsageLabel->setText(std::format("{:.0F}%", *stats.gpuUsagePercent));
    }
  }
  if (m_gpuVramGroup != nullptr) {
    const bool hasVramData = stats.gpuVramUsedBytes.has_value();
    m_gpuVramGroup->setVisible(hasVramData);
    if (hasVramData && m_gpuVramLabel != nullptr) {
      m_gpuVramLabel->setText(formatGpuVramUsed(stats));
    }
  }
  if (m_ramLabel != nullptr) {
    m_ramLabel->setText(std::format("{:.0F}%  {}", stats.ramUsagePercent, formatMemoryUsedTotal(stats)));
  }
  if (m_rxLabel != nullptr) {
    m_rxLabel->setText(FormatUnits::formatDecimalBytesPerSecond(stats.netRxBytesPerSec));
  }
  if (m_txLabel != nullptr) {
    m_txLabel->setText(FormatUnits::formatDecimalBytesPerSecond(stats.netTxBytesPerSec));
  }

  if (const auto uptime = systemUptime()) {
    m_uptime->setText(formatDuration(*uptime));
  }
  m_cpuPctLabel->setTooltip(
      std::format(
          "{} · {} {:.2f} / {:.2f} / {:.2f}", cpuModelName(), i18n::tr("control-center.system.labels.load"),
          stats.loadAvg1, stats.loadAvg5, stats.loadAvg15
      )
  );
  m_gpuUsageLabel->setTooltip(gpuLabel());
  if (stats.swapTotalMb > 0) {
    m_ramLabel->setTooltip(
        i18n::tr("control-center.system.labels.swap")
        + " "
        + FormatUnits::formatBinaryMibUsageAsGib(stats.swapUsedMb, stats.swapTotalMb)
    );
  }
  for (const auto& disk : m_disks) {
    const auto total = static_cast<double>(m_monitor->diskTotalBytes(disk.path));
    const auto available = static_cast<double>(m_monitor->diskAvailBytes(disk.path));
    disk.usage->setText(
        total > 0 ? FormatUnits::formatDecimalBytesUsage(std::max(0.0, total - available), total) : "—"
    );
    disk.bar->setProgress(m_monitor->diskUsagePercent(disk.path) / 100.0F);
  }
}

float SystemTab::scrollProgressForSample(std::chrono::steady_clock::time_point sampledAt) const {
  if (sampledAt == std::chrono::steady_clock::time_point{}) {
    return 1.0F;
  }

  const auto sampleInterval = m_monitor != nullptr ? m_monitor->historySampleInterval()
                                                   : std::chrono::steady_clock::duration{std::chrono::seconds(1)};
  if (sampleInterval.count() <= 0) {
    return 1.0F;
  }

  const auto elapsed = std::chrono::steady_clock::now() - sampledAt;
  const auto clamped = std::clamp(elapsed, std::chrono::steady_clock::duration::zero(), sampleInterval);
  return std::chrono::duration<float>(clamped).count() / std::chrono::duration<float>(sampleInterval).count();
}
