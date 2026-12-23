#include "shell/control_center/tabs/monitor_tab.h"

#include "config/config_service.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "shell/panel/panel_manager.h"
#include "system/brightness/brightness_service.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "wayland/output_scale.h"

#include <algorithm>
#include <format>
#include <memory>
#include <span>
#include <string>

using namespace control_center;

namespace {

  std::string formatDisplayInfo(const BrightnessDisplay& display) {
    // Show the native hardware resolution; the fractionally-scaled logical size confuses
    // users who expect the panel's real pixel count. The scale is surfaced separately below.
    const int physicalWidth = display.physicalWidth;
    const int physicalHeight = display.physicalHeight;
    const int width = physicalWidth > 0 ? physicalWidth : display.logicalWidth;
    const int height = physicalHeight > 0 ? physicalHeight : display.logicalHeight;
    auto info = width > 0 && height > 0
        ? std::format(
              "{} × {}  ·  {:.0f}%", width, height, display.scaleNumerator * 100.0 / wayland::kScaleNumeratorBase
          )
        : i18n::tr("control-center.display.unknown-resolution");
    return display.label == display.id ? info : std::format("{}  ·  {}", display.id, info);
  }

} // namespace

MonitorTab::MonitorTab(BrightnessService* brightness, ConfigService* config)
    : m_brightness(brightness), m_configService(config), m_adjustment(brightness) {}

std::unique_ptr<Flex> MonitorTab::create() {
  const float scale = contentScale();

  auto tab = ui::column({.out = &m_rootLayout, .align = FlexAlign::Stretch});
  auto scroll = ui::scrollView({
      .out = &m_scroll,
      .contentScale = scale,
      .scrollbarVisible = true,
      .viewportPaddingH = 0.0F,
      .viewportPaddingV = 0.0F,
      .flexGrow = 1.0F,
      .configure = [scale](ScrollView& view) {
        view.clearFill();
        view.clearBorder();
        view.content()->setAlign(FlexAlign::Stretch);
        view.content()->setGap(Style::spaceMd * scale);
      },
  });
  tab->addChild(std::move(scroll));
  syncRows();
  return tab;
}

std::unique_ptr<Flex> MonitorTab::createHeaderActions() {
  const float scale = contentScale();
  auto row = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
      ui::button({
          .out = &m_rescanButton,
          .glyph = "refresh",
          .tooltip = i18n::tr("control-center.display.rescan"),
          .onClick =
              [this] {
                if (m_brightness != nullptr) {
                  m_brightness->requestDdcRescan();
                }
              },
          .configure = [scale](Button& button) { configureHeaderButton(button, scale); },
      }),
      ui::button({
          .glyph = "settings",
          .tooltip = i18n::tr("control-center.display.settings"),
          .onClick = [] { PanelManager::instance().openSettingsWindow("displays"); },
          .configure = [scale](Button& button) { configureHeaderButton(button, scale); },
      })
  );
  syncHeaderActions();
  return row;
}

// The rescan only re-runs ddcutil detect, so it is meaningless without DDC/CI.
void MonitorTab::syncHeaderActions() {
  if (m_rescanButton != nullptr) {
    m_rescanButton->setVisible(m_configService != nullptr && m_configService->config().brightness.enableDdcutil);
  }
}

void MonitorTab::setActive(bool active) {
  const bool becameActive = active && !m_active;
  m_active = active;
  if (becameActive && m_brightness != nullptr) {
    m_brightness->requestDdcRefresh();
  }
}

void MonitorTab::onClose() {
  m_adjustment.flush();
  m_rootLayout = nullptr;
  m_scroll = nullptr;
  m_rescanButton = nullptr;
  m_rows.clear();
}

bool MonitorTab::dragging() const noexcept {
  return std::ranges::any_of(m_rows, [](const auto& row) { return row.slider && row.slider->dragging(); });
}

void MonitorTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_rootLayout) {
    syncRows();
    m_rootLayout->setSize(contentWidth, bodyHeight);
    m_rootLayout->layout(renderer);
  }
}

void MonitorTab::doUpdate(Renderer&) {
  syncRows();
  syncHeaderActions();
}

void MonitorTab::syncRows() {
  if (!m_scroll) {
    return;
  }
  std::span<const BrightnessDisplay> displays;
  if (m_brightness) {
    displays = m_brightness->displays();
  }
  auto& list = *m_scroll->content();
  const auto matches = [](const DisplayRow& row, const BrightnessDisplay& display) {
    return row.id == display.id && (row.slider != nullptr) == display.controllable;
  };
  if (list.children().empty() || !std::ranges::equal(m_rows, displays, matches)) {
    m_rows.clear();
    while (!list.children().empty()) {
      list.removeChild(list.children().back().get());
    }
    if (displays.empty()) {
      list.addChild(
          ui::label({
              .text = i18n::tr("control-center.display.no-displays"),
              .font = {.size = Style::fontSizeBody * contentScale()},
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .textAlign = TextAlign::Center,
          })
      );
    }
    for (const auto& display : displays) {
      if (!m_rows.empty()) {
        list.addChild(ui::separator({}));
      }
      addRow(display);
    }
  }

  const float minimum = m_configService ? m_configService->config().brightness.minimumBrightness : 0.0F;
  for (std::size_t i = 0; i < displays.size(); ++i) {
    const auto& display = displays[i];
    const auto& row = m_rows[i];
    auto name = display.label;
    if (const auto suffix = " (" + display.id + ")"; name.ends_with(suffix)) {
      name.resize(name.size() - suffix.size());
    }
    row.name->setText(name);
    row.details->setText(formatDisplayInfo(display));
    if (row.slider && !row.slider->dragging()) {
      const auto value = std::max(m_adjustment.value(display), minimum);
      m_syncingSlider = true;
      row.slider->setRange(minimum, 1.0);
      row.slider->setValue(value);
      m_syncingSlider = false;
      row.percent->setText(std::format("{:.0f}%", value * 100));
    }
  }
}

void MonitorTab::addRow(const BrightnessDisplay& display) {
  const float scale = contentScale();
  auto& row = m_rows.emplace_back(DisplayRow{.id = display.id});
  auto line = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceMd * scale, .minHeight = Style::controlHeightLg * scale},
      ui::glyph({
          .glyph = "device-desktop",
          .glyphSize = kRowGlyphSize * scale,
          .color = colorSpecFromRole(ColorRole::Primary),
      }),
      levelLabels(
          scale, {.out = &row.name, .ellipsize = TextEllipsize::End},
          {.out = &row.details, .ellipsize = TextEllipsize::End}
      )
  );
  if (display.controllable) {
    auto percent = levelPercent(scale, &row.percent);
    line->addChild(levelSlider(
        scale, &row.slider, 1.0,
        [this, id = display.id, label = row.percent](double value) {
          if (m_syncingSlider) {
            return;
          }
          if (const auto* current = m_brightness->findDisplay(id); current && current->controllable) {
            m_adjustment.queue(*current, static_cast<float>(value));
            label->setText(std::format("{:.0f}%", value * 100));
          }
        },
        [this] { m_adjustment.flush(); }
    ));
    line->addChild(std::move(percent));
  } else {
    line->addChild(
        ui::label({
            .text = i18n::tr("control-center.display.unavailable"),
            .font = {.size = Style::fontSizeBody * scale},
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        })
    );
  }
  m_scroll->content()->addChild(std::move(line));
}
