#pragma once

#include "core/timer_manager.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/audio/device_card.h"
#include "shell/control_center/tabs/audio/device_menu.h"
#include "ui/signal.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class ConfigService;
class EasyEffectsService;
class Flex;
class MprisService;
class Node;
class PipeWireService;
class RenderContext;
class Renderer;
class ScrollView;
class WaylandConnection;

class AudioTab : public Tab {
public:
  AudioTab(
      PipeWireService* audio, EasyEffectsService* easyEffects, MprisService* mpris, ConfigService* config,
      WaylandConnection* wayland, RenderContext* renderContext
  );
  ~AudioTab() override;

  std::unique_ptr<Flex> create() override;
  const ScrollView* sizingScroll() const noexcept override { return m_programScroll; }
  void onClose() override;
  bool dismissTransientUi() override;
  bool dragging() const noexcept;

private:
  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;
  void rebuildProgramVolumes(Renderer& renderer);
  void syncProgramVolumeRows();
  void queueProgramSinkVolume(std::uint32_t id, float value);
  void flushPendingProgramVolumes();
  float sliderMaximum() const;

  void openProgramRoutingMenu(Node* anchor, std::uint32_t programStreamId);

  PipeWireService* m_audio = nullptr;
  EasyEffectsService* m_easyEffects = nullptr;
  MprisService* m_mpris = nullptr;
  ConfigService* m_config = nullptr;
  Signal<>::ScopedConnection m_appIconColorizeConn;
  AudioDeviceMenu m_deviceMenu;
  AudioDeviceCard m_output;
  AudioDeviceCard m_input;

  Flex* m_rootLayout = nullptr;
  ScrollView* m_programScroll = nullptr;
  Flex* m_programList = nullptr;
  std::vector<Flex*> m_programRows;
  std::string m_lastProgramListKey;
  float m_lastProgramSliderMax = -1.0F;

  Timer m_programSinkDebounceTimer;
  std::uint32_t m_pendingProgramSinkId = 0;
  float m_pendingProgramSinkVolume = -1.0F;
};
