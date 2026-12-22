#pragma once

#include "config/config_types.h"
#include "shell/panel/panel.h"

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class Button;
class Flex;
class Glyph;
class Label;
class ScrollView;
class CountdownRing;
class Renderer;
class ConfigService;
class SessionActionRunner;

class SessionPanel : public Panel {
public:
  explicit SessionPanel(ConfigService* config, SessionActionRunner& actionRunner)
      : m_config(config), m_actionRunner(&actionRunner) {}

  void create() override;
  void onOpen(std::string_view context) override;
  void onClose() override;
  void onFrameTick(float deltaMs, Renderer& renderer) override;
  bool handleGlobalKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit, bool repeat) override;

  float preferredWidth() const override;
  float preferredHeight() const override;
  bool hasDecoration() const override { return true; }
  // A closing surface still gets frame ticks. Discard a pending action as soon as the menu is dismissed.
  bool wantsCloseAnimation() const noexcept override { return !m_pendingCountdown; }
  LayerShellKeyboard keyboardMode() const override { return LayerShellKeyboard::Exclusive; }
  PanelPlacement panelPlacement() const noexcept override;

private:
  struct ActionView {
    Button* button = nullptr;
    Glyph* glyph = nullptr;
    Flex* shortcut = nullptr;
    Label* shortcutText = nullptr;
    CountdownRing* ring = nullptr;
  };

  struct PendingCountdown {
    std::size_t index = 0;
    double remainingMs = 0.0;
    double totalMs = 0.0;
  };

  void doLayout(Renderer& renderer, float width, float height) override;
  void doUpdate(Renderer&) override {}
  void onPanelCardOpacityChanged(float opacity) override;
  void armEntry(std::size_t index);
  void executeEntry(std::size_t index);
  void cancelCountdown();
  void updateSelectionVisuals();
  std::vector<SessionPanelActionConfig> effectiveActions() const;
  std::unique_ptr<Button> createActionButton(std::size_t index);
  std::size_t columnCount(std::size_t count) const;

  ScrollView* m_scroll = nullptr;
  std::vector<SessionPanelActionConfig> m_visibleEntries;
  std::vector<ActionView> m_actions;
  std::optional<std::size_t> m_selectedIndex;
  std::optional<PendingCountdown> m_pendingCountdown;
  bool m_actionQueued = false;
  ConfigService* m_config = nullptr;
  SessionActionRunner* m_actionRunner = nullptr;
};
