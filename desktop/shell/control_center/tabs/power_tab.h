#pragma once

#include "shell/control_center/tab.h"

#include <cstdint>
#include <string>
#include <vector>

class Flex;
class Glyph;
class Label;
class ProgressBar;
class Renderer;
class Segmented;
class Toggle;
class UPowerService;
class PowerProfilesService;
class PowerTabTestAccess;
struct UPowerChargeLimitState;

class PowerTab : public Tab {
public:
  PowerTab(UPowerService* upower, PowerProfilesService* powerProfiles);

  std::unique_ptr<Flex> create() override;
  const ScrollView* sizingScroll() const noexcept override { return m_scroll; }
  void onClose() override;

private:
  friend class PowerTabTestAccess;

  enum class ChargeLimitMode : std::uint8_t {
    Unsupported,
    UPowerActive,
    UPowerDisabled,
    ExternallyManaged,
    FirmwareManaged,
    ReadOnly,
  };

  struct ChargeLimitControlState {
    bool visible = false;
    bool checked = false;
    bool enabled = false;

    bool operator==(const ChargeLimitControlState&) const = default;
  };

  static ChargeLimitMode classifyChargeLimit(const UPowerChargeLimitState& state) noexcept;
  static ChargeLimitControlState chargeLimitControlState(const UPowerChargeLimitState& state) noexcept;
  static bool shouldShowChargeLimit(const UPowerChargeLimitState& state) noexcept;

  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;

  void buildBattery(Flex& root, float scale);
  void buildProfiles(Flex& root, float scale);
  void buildPeripherals(Flex& root, float scale);

  void sync();
  void syncBatteryStatus();
  void syncBatteryHealth();
  void rebuildChargeLimits();
  void syncPowerProfiles();
  void rebuildPeripherals();
  void syncSections();

  UPowerService* m_upower = nullptr;
  PowerProfilesService* m_powerProfiles = nullptr;

  Flex* m_root = nullptr;
  ScrollView* m_scroll = nullptr;

  // Battery level, health and charging limits
  Flex* m_batterySection = nullptr;
  Flex* m_statusRow = nullptr;
  Glyph* m_statusGlyph = nullptr;
  Label* m_statusDetails = nullptr;
  ProgressBar* m_levelBar = nullptr;
  Label* m_percentLabel = nullptr;
  Flex* m_healthRow = nullptr;
  ProgressBar* m_healthBar = nullptr;
  Label* m_healthLabel = nullptr;
  Flex* m_chargingList = nullptr;
  struct ChargeLimitRow {
    Flex* row = nullptr;
    Label* nameLabel = nullptr;
    Label* behaviorLabel = nullptr;
    Label* configuredLabel = nullptr;
    Label* managementLabel = nullptr;
    Label* errorLabel = nullptr;
    Toggle* toggle = nullptr;
  };
  std::vector<ChargeLimitRow> m_chargeLimitRows;
  std::string m_lastChargeLimitKey;

  // Power profiles
  Flex* m_profilesSection = nullptr;
  Segmented* m_profiles = nullptr;
  Label* m_inhibitedLabel = nullptr;
  std::vector<std::string> m_profileOrder;
  bool m_syncingProfiles = false;

  // Peripheral batteries
  Flex* m_peripheralsSection = nullptr;
  Flex* m_peripheralsList = nullptr;

  struct PeripheralRow {
    Flex* row = nullptr;
    Label* pctLabel = nullptr;
    ProgressBar* bar = nullptr;
  };
  std::vector<PeripheralRow> m_peripheralRows;
  std::string m_lastPeripheralKey;
};
