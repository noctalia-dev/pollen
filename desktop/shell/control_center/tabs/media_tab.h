#pragma once

#include "shell/control_center/tab.h"
#include "shell/media/media_player.h"

#include <memory>

class Button;
class ConfigService;
class ContextMenuPopup;
class HttpClient;
class MprisService;
class PipeWireSpectrum;
class RenderContext;
class WaylandConnection;

class MediaTab : public Tab {
public:
  MediaTab(
      MprisService* mpris, HttpClient* httpClient, PipeWireSpectrum* spectrum, ConfigService* config,
      WaylandConnection* wayland, RenderContext* renderContext
  );
  ~MediaTab() override;

  std::unique_ptr<Flex> create() override;
  std::unique_ptr<Flex> createHeaderActions() override;
  float waveInset() const noexcept { return m_showVisualizer ? scaled(Style::spaceLg) : 0.0F; }
  void onFrameTick(float deltaMs, Renderer& renderer) override;
  void setActive(bool active) override;
  void onClose() override;
  bool dismissTransientUi() override;

private:
  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  void toggleVisualizer();
  void openPlayerMenu();

  MprisService* m_mpris = nullptr;
  ConfigService* m_config = nullptr;
  WaylandConnection* m_wayland = nullptr;
  RenderContext* m_renderContext = nullptr;
  MediaPlayer m_player;
  bool m_active = false;
  bool m_showVisualizer = true;

  Flex* m_rootLayout = nullptr;
  Button* m_playerMenuButton = nullptr;
  std::unique_ptr<ContextMenuPopup> m_playerMenuPopup;
};
