#include "shell/control_center/tabs/power_tab.h"

#include "dbus/power/power_profiles_service.h"
#include "dbus/upower/upower_service.h"
#include "i18n/i18n.h"
#include "render/core/renderer.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/controls/toggle.h"
#include "ui/palette.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace control_center;

namespace {

  ColorRole healthRole(double health) {
    if (health >= 80.0) {
      return ColorRole::Primary;
    }
    if (health >= 50.0) {
      return ColorRole::Tertiary;
    }
    return ColorRole::Error;
  }

  ColorRole levelRole(const UPowerState& state) {
    const bool low = state.state == BatteryState::Discharging && state.percentage <= 20.0;
    return low ? ColorRole::Error : ColorRole::Primary;
  }

  std::unique_ptr<Flex> powerRow(float scale, std::string glyph, Glyph** out = nullptr) {
    return ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceMd * scale, .minHeight = Style::controlHeightLg * scale},
        ui::glyph({
            .out = out,
            .glyph = std::move(glyph),
            .glyphSize = kRowGlyphSize * scale,
            .color = colorSpecFromRole(ColorRole::Primary),
        })
    );
  }

  void addLevel(Flex& row, float scale, ProgressBar** bar, Label** percent) {
    row.addChild(
        ui::progressBar({
            .out = bar,
            .fill = colorSpecFromRole(ColorRole::Primary),
            .track = colorSpecFromRole(ColorRole::OnSurface, 0.2F),
            .radius = Style::spaceSm * scale * 0.5F,
            .progress = 0.0F,
            .height = Style::spaceSm * scale,
            .flexGrow = 1.0F,
        })
    );
    row.addChild(levelPercent(scale, percent));
  }

  // Every section starts with a divider, which syncSections() hides on the first visible one.
  Flex* addSection(Flex& root, float scale) {
    Flex* section = nullptr;
    root.addChild(
        ui::column(
            {.out = &section, .align = FlexAlign::Stretch, .gap = Style::spaceMd * scale, .visible = false},
            ui::separator({})
        )
    );
    return section;
  }

  std::string thresholdBehavior(const std::optional<std::uint32_t>& start, const std::optional<std::uint32_t>& end) {
    if (start.has_value() && end.has_value()) {
      return i18n::tr(
          "control-center.power.charging.starts-stops", "start", std::to_string(*start), "end", std::to_string(*end)
      );
    }
    if (start.has_value()) {
      return i18n::tr("control-center.power.charging.starts", "start", std::to_string(*start));
    }
    if (end.has_value()) {
      return i18n::tr("control-center.power.charging.stops", "end", std::to_string(*end));
    }
    return {};
  }

  bool sameThresholds(const UPowerChargeLimitState& state) {
    return state.configuredStart == state.effectiveStart && state.configuredEnd == state.effectiveEnd;
  }

} // namespace

PowerTab::ChargeLimitMode PowerTab::classifyChargeLimit(const UPowerChargeLimitState& state) noexcept {
  if (!state.requestPending && state.enabledAvailable && !state.enabled && state.hasRestrictiveThreshold()) {
    return ChargeLimitMode::ExternallyManaged;
  }

  const bool firmware = state.supportedSettings.has_value() && ((*state.supportedSettings & 4U) != 0U);
  const bool hasNumericThreshold = state.configuredStart.has_value()
      || state.configuredEnd.has_value()
      || state.effectiveStart.has_value()
      || state.effectiveEnd.has_value();
  const bool controllable = state.supported && state.methodAvailable && state.enabledAvailable;
  if (controllable) {
    if (!state.enabled) {
      return ChargeLimitMode::UPowerDisabled;
    }
    return firmware && !hasNumericThreshold ? ChargeLimitMode::FirmwareManaged : ChargeLimitMode::UPowerActive;
  }

  if (state.supported && firmware && !hasNumericThreshold) {
    return ChargeLimitMode::FirmwareManaged;
  }
  if (state.supported || hasNumericThreshold) {
    return ChargeLimitMode::ReadOnly;
  }
  return ChargeLimitMode::Unsupported;
}

PowerTab::ChargeLimitControlState PowerTab::chargeLimitControlState(const UPowerChargeLimitState& state) noexcept {
  const ChargeLimitMode mode = classifyChargeLimit(state);
  ChargeLimitControlState control;
  const bool controllable = state.supported && state.methodAvailable && state.enabledAvailable;
  control.visible = mode == ChargeLimitMode::ExternallyManaged
      || (controllable
          && (mode == ChargeLimitMode::UPowerActive
              || mode == ChargeLimitMode::UPowerDisabled
              || mode == ChargeLimitMode::FirmwareManaged));
  control.checked = mode == ChargeLimitMode::ExternallyManaged ? true : state.requestedEnabled.value_or(state.enabled);
  control.enabled = control.visible && mode != ChargeLimitMode::ExternallyManaged && !state.requestPending;
  return control;
}

bool PowerTab::shouldShowChargeLimit(const UPowerChargeLimitState& state) noexcept {
  const bool hasNumericThreshold = state.configuredStart.has_value()
      || state.configuredEnd.has_value()
      || state.effectiveStart.has_value()
      || state.effectiveEnd.has_value();
  const bool firmwareManaged = state.supportedSettings.has_value() && ((*state.supportedSettings & 4U) != 0U);
  return hasNumericThreshold || firmwareManaged || chargeLimitControlState(state).visible;
}

PowerTab::PowerTab(UPowerService* upower, PowerProfilesService* powerProfiles)
    : m_upower(upower), m_powerProfiles(powerProfiles) {}

std::unique_ptr<Flex> PowerTab::create() {
  const float scale = contentScale();

  auto tab = ui::column({.out = &m_root, .align = FlexAlign::Stretch});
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
        view.content()->setDirection(FlexDirection::Vertical);
        view.content()->setAlign(FlexAlign::Stretch);
        view.content()->setGap(Style::spaceMd * scale);
      },
  });

  auto& content = *scroll->content();
  if (m_upower != nullptr) {
    buildBattery(content, scale);
  }
  buildProfiles(content, scale);
  if (m_upower != nullptr) {
    buildPeripherals(content, scale);
  }

  tab->addChild(std::move(scroll));
  return tab;
}

void PowerTab::buildBattery(Flex& root, float scale) {
  m_batterySection = addSection(root, scale);

  auto status = powerRow(scale, batteryGlyphName(0.0, BatteryState::Unknown), &m_statusGlyph);
  m_statusRow = status.get();
  status->addChild(levelLabels(
      scale, {.text = i18n::tr("control-center.power.battery"), .ellipsize = TextEllipsize::End},
      {.out = &m_statusDetails, .ellipsize = TextEllipsize::End}
  ));
  addLevel(*status, scale, &m_levelBar, &m_percentLabel);
  m_batterySection->addChild(std::move(status));

  auto health = powerRow(scale, "heartbeat");
  m_healthRow = health.get();
  health->addChild(levelLabels(
      scale, {.text = i18n::tr("control-center.power.health"), .ellipsize = TextEllipsize::End},
      {.text = i18n::tr("control-center.power.design-capacity"), .ellipsize = TextEllipsize::End}
  ));
  addLevel(*health, scale, &m_healthBar, &m_healthLabel);
  m_batterySection->addChild(std::move(health));

  m_batterySection->addChild(
      ui::column({.out = &m_chargingList, .align = FlexAlign::Stretch, .gap = Style::spaceMd * scale})
  );
}

void PowerTab::buildProfiles(Flex& root, float scale) {
  if (m_powerProfiles == nullptr) {
    return;
  }

  m_profileOrder.clear();
  const auto& available = m_powerProfiles->profiles();
  for (const auto& candidate : powerProfileOrder()) {
    if (std::ranges::find(available, candidate) != available.end()) {
      m_profileOrder.emplace_back(candidate);
    }
  }
  if (m_profileOrder.empty()) {
    return;
  }

  std::vector<ui::SegmentedOption> options;
  options.reserve(m_profileOrder.size());
  for (const auto& profile : m_profileOrder) {
    options.push_back({.label = profileLabel(profile), .glyph = std::string(profileGlyphName(profile))});
  }

  m_profilesSection = addSection(root, scale);
  auto row = powerRow(scale, "bolt");
  row->addChild(levelLabels(
      scale, {.text = i18n::tr("control-center.power.power-profile"), .ellipsize = TextEllipsize::End},
      {.out = &m_inhibitedLabel,
       .text = i18n::tr("control-center.power.performance-inhibited"),
       .ellipsize = TextEllipsize::End,
       .visible = false}
  ));
  row->addChild(
      ui::segmented({
          .out = &m_profiles,
          .options = std::move(options),
          .fontSize = Style::fontSizeCaption,
          .scale = scale,
          .surfaceOpacity = panelCardOpacity(),
          .equalSegmentWidths = true,
          .flexGrow = 2.0F,
          .onChange = [this](std::size_t index) {
            if (m_syncingProfiles || m_powerProfiles == nullptr || index >= m_profileOrder.size()) {
              return;
            }
            (void)m_powerProfiles->setActiveProfile(m_profileOrder[index]);
          },
      })
  );
  m_profilesSection->addChild(std::move(row));
}

void PowerTab::buildPeripherals(Flex& root, float scale) {
  m_peripheralsSection = addSection(root, scale);
  m_peripheralsSection->addChild(
      ui::label(
          {.text = i18n::tr("control-center.power.peripherals"),
           .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold}}
      )
  );
  m_peripheralsSection->addChild(
      ui::column({.out = &m_peripheralsList, .align = FlexAlign::Stretch, .gap = Style::spaceXs * scale})
  );
}

void PowerTab::onClose() {
  m_root = nullptr;
  m_scroll = nullptr;
  m_batterySection = nullptr;
  m_statusRow = nullptr;
  m_statusGlyph = nullptr;
  m_statusDetails = nullptr;
  m_levelBar = nullptr;
  m_percentLabel = nullptr;
  m_healthRow = nullptr;
  m_healthBar = nullptr;
  m_healthLabel = nullptr;
  m_chargingList = nullptr;
  m_chargeLimitRows.clear();
  m_lastChargeLimitKey.clear();
  m_profilesSection = nullptr;
  m_profiles = nullptr;
  m_inhibitedLabel = nullptr;
  m_peripheralsSection = nullptr;
  m_peripheralsList = nullptr;
  m_peripheralRows.clear();
  m_lastPeripheralKey.clear();
}

void PowerTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_root == nullptr) {
    return;
  }
  sync();
  m_root->setSize(contentWidth, bodyHeight);
  m_root->layout(renderer);
}

void PowerTab::doUpdate(Renderer& /*renderer*/) { sync(); }

void PowerTab::sync() {
  syncBatteryStatus();
  syncBatteryHealth();
  rebuildChargeLimits();
  syncPowerProfiles();
  rebuildPeripherals();
  syncSections();
}

void PowerTab::syncSections() {
  if (m_batterySection != nullptr) {
    m_batterySection->setVisible(m_statusRow->visible() || m_healthRow->visible() || m_chargingList->visible());
  }
  if (m_profilesSection != nullptr) {
    m_profilesSection->setVisible(true);
  }
  if (m_peripheralsSection != nullptr) {
    m_peripheralsSection->setVisible(!m_peripheralRows.empty());
  }

  bool first = true;
  for (Flex* section : {m_batterySection, m_profilesSection, m_peripheralsSection}) {
    if (section != nullptr && section->visible()) {
      section->children().front()->setVisible(!first);
      first = false;
    }
  }
}

void PowerTab::rebuildChargeLimits() {
  if (m_chargingList == nullptr || m_upower == nullptr) {
    return;
  }

  std::vector<UPowerDeviceInfo> batteries;
  for (auto& device : m_upower->batteryDevices()) {
    if (device.isLaptopBattery() && device.isPresent && shouldShowChargeLimit(device.chargeLimit)) {
      batteries.push_back(std::move(device));
    }
  }

  std::string key = std::to_string(batteries.size()) + ':';
  for (const auto& battery : batteries) {
    key += battery.path;
    key += ';';
  }

  if (key != m_lastChargeLimitKey) {
    m_lastChargeLimitKey = key;
    for (auto& entry : m_chargeLimitRows) {
      if (entry.row != nullptr) {
        m_chargingList->removeChild(entry.row);
      }
    }
    m_chargeLimitRows.clear();

    const float scale = contentScale();
    for (const auto& battery : batteries) {
      ChargeLimitRow entry;
      auto row = powerRow(scale, "plug");
      entry.row = row.get();
      auto labels = levelLabels(
          scale, {.out = &entry.nameLabel, .ellipsize = TextEllipsize::End},
          {.out = &entry.behaviorLabel, .ellipsize = TextEllipsize::End}
      );
      const auto addNote = [&](Label** out, ColorRole color) {
        labels->addChild(
            ui::label({
                .out = out,
                .font = {.size = Style::fontSizeCaption * scale},
                .color = colorSpecFromRole(color),
                .visible = false,
            })
        );
      };
      addNote(&entry.configuredLabel, ColorRole::OnSurfaceVariant);
      addNote(&entry.managementLabel, ColorRole::OnSurfaceVariant);
      addNote(&entry.errorLabel, ColorRole::Error);
      row->addChild(std::move(labels));
      row->addChild(
          ui::toggle({
              .out = &entry.toggle,
              .checkedImmediate = battery.chargeLimit.enabled,
              .toggleSize = ToggleSize::Medium,
              .scale = scale,
              .visible = false,
              .onChange = [this, path = battery.path](bool checked) {
                if (m_upower != nullptr) {
                  (void)m_upower->enableChargeThreshold(path, checked);
                }
              },
          })
      );
      m_chargingList->addChild(std::move(row));
      m_chargeLimitRows.push_back(entry);
    }
  }

  m_chargingList->setVisible(!batteries.empty());
  for (std::size_t i = 0; i < batteries.size() && i < m_chargeLimitRows.size(); ++i) {
    const auto& state = batteries[i].chargeLimit;
    auto& row = m_chargeLimitRows[i];
    const ChargeLimitMode mode = classifyChargeLimit(state);
    const bool permitsFullCharge = (state.enabledAvailable && !state.enabled && !state.hasRestrictiveThreshold())
        || (state.effectiveEnd == 100U && (!state.effectiveStart.has_value() || state.effectiveStart == 0U));
    const ChargeLimitControlState control = chargeLimitControlState(state);
    std::string name = i18n::tr(
        control.visible ? "control-center.power.charging.use-thresholds" : "control-center.power.charging.title"
    );
    if (batteries.size() > 1) {
      name += "  ·  " + deviceDisplayName(batteries[i]);
    }
    row.nameLabel->setText(name);
    const std::string effective = thresholdBehavior(state.effectiveStart, state.effectiveEnd);
    const std::string configured = thresholdBehavior(state.configuredStart, state.configuredEnd);
    const bool presentConfiguredAsPrimary =
        control.visible && mode != ChargeLimitMode::ExternallyManaged && control.checked && !configured.empty();
    std::string behavior = control.visible && mode != ChargeLimitMode::ExternallyManaged && !control.checked
        ? i18n::tr("control-center.power.charging.full-charge")
        : (presentConfiguredAsPrimary
               ? configured
               : (permitsFullCharge ? i18n::tr("control-center.power.charging.full-charge") : effective));
    if (behavior.empty()) {
      if (mode == ChargeLimitMode::FirmwareManaged) {
        behavior = i18n::tr("control-center.power.charging.firmware-managed");
      } else {
        behavior = i18n::tr("control-center.power.charging.unreadable");
      }
    }
    row.behaviorLabel->setText(behavior);

    const bool showConfigured = (mode == ChargeLimitMode::ExternallyManaged || !control.visible)
        && !configured.empty()
        && !sameThresholds(state);
    row.configuredLabel->setVisible(showConfigured);
    if (showConfigured) {
      row.configuredLabel->setText(i18n::tr("control-center.power.charging.configured", "limits", configured));
    }

    std::string management;
    if (mode == ChargeLimitMode::ExternallyManaged) {
      management = i18n::tr("control-center.power.charging.externally-managed");
    } else if (mode == ChargeLimitMode::Unsupported) {
      management = i18n::tr("control-center.power.charging.unsupported");
    } else if (mode == ChargeLimitMode::ReadOnly || (mode == ChargeLimitMode::FirmwareManaged && !control.visible)) {
      management = i18n::tr("control-center.power.charging.display-only");
    }
    row.managementLabel->setVisible(!management.empty());
    if (!management.empty()) {
      row.managementLabel->setText(management);
    }

    row.toggle->setVisible(control.visible);
    if (control.visible) {
      row.toggle->setCheckedImmediate(control.checked);
      row.toggle->setEnabled(control.enabled);
    }

    const bool hasError = state.operationError != ChargeLimitOperationError::None;
    row.errorLabel->setVisible(hasError);
    if (hasError) {
      row.errorLabel->setText(
          i18n::tr(
              state.operationError == ChargeLimitOperationError::PermissionDenied
                  ? "control-center.power.charging.error-denied"
                  : "control-center.power.charging.error-failed"
          )
      );
    }
  }
}

void PowerTab::syncBatteryStatus() {
  if (m_statusRow == nullptr || m_upower == nullptr) {
    return;
  }

  // A peripheral backing the default state is already listed under Connected Devices.
  const UPowerState& state = m_upower->state();
  const bool visible = state.isPresent && m_upower->statePeripheralPath().empty();
  m_statusRow->setVisible(visible);
  if (!visible) {
    return;
  }

  m_statusGlyph->setGlyph(batteryGlyphName(state.percentage, state.state));
  m_percentLabel->setText(std::format("{:.0F}%", state.percentage));
  m_levelBar->setProgress(static_cast<float>(std::clamp(state.percentage / 100.0, 0.0, 1.0)));
  m_levelBar->setFill(colorSpecFromRole(levelRole(state)));

  std::string details;
  const bool charging = state.state == BatteryState::Charging || state.state == BatteryState::PendingCharge;
  const std::int64_t seconds = charging ? state.timeToFull : state.timeToEmpty;
  if (seconds > 0) {
    details = i18n::tr(
        charging ? "control-center.power.time-to-full" : "control-center.power.time-to-empty", "time",
        formatDuration(std::chrono::seconds{seconds})
    );
  } else {
    details = batteryStateLabel(state.state);
  }
  if (state.energyRate > 0.0) {
    details += std::format("  ·  {:.1F} W", state.energyRate);
  }
  m_statusDetails->setText(details);
}

void PowerTab::syncPowerProfiles() {
  if (m_profiles == nullptr || m_powerProfiles == nullptr || m_profileOrder.empty()) {
    return;
  }

  const auto& active = m_powerProfiles->activeProfile();
  const auto it = std::ranges::find(m_profileOrder, active);
  if (it != m_profileOrder.end()) {
    const auto index = static_cast<std::size_t>(std::distance(m_profileOrder.begin(), it));
    if (index != m_profiles->selectedIndex()) {
      m_syncingProfiles = true;
      m_profiles->setSelectedIndex(index);
      m_syncingProfiles = false;
    }
  }

  m_inhibitedLabel->setVisible(!m_powerProfiles->state().performanceInhibited.empty());
}

void PowerTab::syncBatteryHealth() {
  if (m_healthRow == nullptr || m_upower == nullptr) {
    return;
  }

  const UPowerDeviceInfo* battery = m_upower->defaultSystemBattery();
  const std::optional<double> health = battery != nullptr ? battery->healthPercent() : std::nullopt;
  m_healthRow->setVisible(health.has_value());
  if (!health) {
    return;
  }

  m_healthLabel->setText(std::format("{:.0F}%", *health));
  m_healthBar->setProgress(static_cast<float>(*health / 100.0));
  m_healthBar->setFill(colorSpecFromRole(healthRole(*health)));
}

void PowerTab::rebuildPeripherals() {
  if (m_peripheralsList == nullptr || m_upower == nullptr) {
    return;
  }

  std::vector<UPowerDeviceInfo> peripherals;
  for (auto& device : m_upower->batteryDevices()) {
    if (!device.isLaptopBattery() && device.isPresent) {
      peripherals.push_back(std::move(device));
    }
  }

  std::string key;
  for (const auto& device : peripherals) {
    key += device.path;
    key += ';';
  }

  const bool structuralChange = key != m_lastPeripheralKey;
  if (structuralChange) {
    m_lastPeripheralKey = key;

    for (auto& entry : m_peripheralRows) {
      if (entry.row != nullptr) {
        m_peripheralsList->removeChild(entry.row);
      }
    }
    m_peripheralRows.clear();

    const float scale = contentScale();
    for (const auto& device : peripherals) {
      PeripheralRow entry;
      auto row = powerRow(scale, batteryDeviceGlyphName(device.type));
      entry.row = row.get();
      row->addChild(
          ui::label({
              .text = deviceDisplayName(device),
              .font = {.size = Style::fontSizeBody * scale},
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
              .flexGrow = 1.0F,
          })
      );
      addLevel(*row, scale, &entry.bar, &entry.pctLabel);
      m_peripheralsList->addChild(std::move(row));
      m_peripheralRows.push_back(entry);
    }
  }

  for (std::size_t i = 0; i < m_peripheralRows.size(); ++i) {
    const auto& state = peripherals[i].state;
    m_peripheralRows[i].pctLabel->setText(std::format("{:.0F}%", state.percentage));
    m_peripheralRows[i].bar->setProgress(static_cast<float>(std::clamp(state.percentage / 100.0, 0.0, 1.0)));
    m_peripheralRows[i].bar->setFill(colorSpecFromRole(levelRole(state)));
  }
}
