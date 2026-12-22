#pragma once

#include "shell/control_center/brightness_adjustment.h"
#include "shell/control_center/tab.h"

#include <string>
#include <vector>

class BrightnessService;
class Button;
class ConfigService;
class Flex;
struct BrightnessDisplay;
class Label;
class Renderer;
class ScrollView;
class Slider;

class MonitorTab : public Tab {
public:
  MonitorTab(BrightnessService* brightness, ConfigService* config);

  std::unique_ptr<Flex> create() override;
  const ScrollView* sizingScroll() const noexcept override { return m_scroll; }
  std::unique_ptr<Flex> createHeaderActions() override;
  void setActive(bool active) override;
  void onClose() override;
  bool dragging() const noexcept;

private:
  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  void syncHeaderActions();
  void syncRows();
  void addRow(const BrightnessDisplay& display);

  BrightnessService* m_brightness = nullptr;
  ConfigService* m_configService = nullptr;

  struct DisplayRow {
    std::string id;
    Label* name = nullptr;
    Label* details = nullptr;
    Slider* slider = nullptr;
    Label* percent = nullptr;
  };

  Flex* m_rootLayout = nullptr;
  ScrollView* m_scroll = nullptr;
  Button* m_rescanButton = nullptr;
  std::vector<DisplayRow> m_rows;

  control_center::BrightnessAdjustment m_adjustment;
  bool m_syncingSlider = false;
  bool m_active = false;
};
