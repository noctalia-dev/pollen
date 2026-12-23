#pragma once

#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/audio/device_card.h"
#include "shell/control_center/tabs/audio/device_menu.h"
#include "shell/control_center/tabs/audio/program_list.h"
#include "ui/signal.h"

#include <memory>

class ConfigService;
class EasyEffectsService;
class Flex;
class MprisService;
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
  const ScrollView* sizingScroll() const noexcept override { return m_programs.scroll(); }
  void onClose() override;
  bool dismissTransientUi() override;
  bool dragging() const noexcept;

private:
  void doLayout(Renderer& renderer, float contentWidth, float bodyHeight) override;
  void doUpdate(Renderer& renderer) override;

  EasyEffectsService* m_easyEffects = nullptr;
  Signal<>::ScopedConnection m_appIconColorizeConn;
  AudioDeviceMenu m_deviceMenu;
  AudioDeviceCard m_output;
  AudioDeviceCard m_input;
  ProgramVolumeList m_programs;

  Flex* m_rootLayout = nullptr;
};
