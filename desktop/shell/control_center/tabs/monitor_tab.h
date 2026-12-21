#pragma once

#include "shell/control_center/brightness_adjustment.h"
#include "shell/control_center/tab.h"

#include <string>
#include <vector>

class BrightnessService;
class Button;
class ConfigService;
class Flex;
class Glyph;
class Label;
class Renderer;
class ScrollView;
class Slider;

class MonitorTab : public Tab {
public:
  MonitorTab(BrightnessService* brightness, ConfigService* config);

  std::unique_ptr<Flex> create() override;
  const ScrollView* sizingScroll() const noexcept override { return m_cardsScroll; }
  std::unique_ptr<Flex> createHeaderActions() override;
  void setActive(bool active) override;
  void onClose() override;
  bool dragging() const noexcept;

private:
  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  void syncHeaderActions();
  void rebuildCards(Renderer& renderer);

  BrightnessService* m_brightness = nullptr;
  ConfigService* m_configService = nullptr;

  struct DisplayCard {
    std::string displayId;
    Flex* card = nullptr;
    Label* nameLabel = nullptr;
    Label* detailsLabel = nullptr;
    Glyph* icon = nullptr;
    Slider* slider = nullptr;
    Label* valueLabel = nullptr;
    float lastBrightness = -1.0F;
    bool lastControllable = true;
    std::string lastDisplayInfo;
  };

  Flex* m_rootLayout = nullptr;
  Flex* m_emptyState = nullptr;
  ScrollView* m_cardsScroll = nullptr;
  Flex* m_cardsLayout = nullptr;
  Button* m_rescanButton = nullptr;
  std::vector<DisplayCard> m_cards;
  std::string m_lastDisplayListKey;

  control_center::BrightnessAdjustment m_adjustment;
  bool m_syncingSlider = false;
  bool m_active = false;
};
