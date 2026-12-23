#pragma once

#include "icons/app_icon_state.h"
#include "ui/controls/flex.h"
#include "ui/palette.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class Button;
class Image;
class Label;
class PipeWireService;
class Slider;
struct AudioNode;
struct MprisPlayerInfo;

// One application stream: mute, icon, names, output route and volume.
class ProgramVolumeRow : public Flex {
public:
  struct Callbacks {
    std::function<void(float volume)> queueVolume;
    std::function<void()> commitVolume;
    std::function<void(const Node& anchor)> openRoutingMenu;
  };

  ProgramVolumeRow(PipeWireService& audio, std::uint32_t id, float sliderMax, float scale, Callbacks callbacks);

  void setIconColorization(std::optional<ColorSpec> tint);
  void
  syncFromNode(const AudioNode& node, const MprisPlayerInfo* player, float sliderMax, std::size_t mprisPlayerCount);

  std::uint32_t id() const noexcept { return m_id; }
  bool dragging() const noexcept;

private:
  void doLayout(Renderer& renderer) override;
  LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override;
  void doArrange(Renderer& renderer, const LayoutRect& rect) override;

  PipeWireService& m_audio;
  std::uint32_t m_id;
  Callbacks m_callbacks;

  Image* m_icon = nullptr;
  float m_iconSize = 0.0F;
  Label* m_appNameLabel = nullptr;
  Label* m_subtitleLabel = nullptr;

  AppIconState m_iconState;
  bool m_iconDirty = true;
  std::string m_appId;
  std::string m_desktopIcon;
  std::string m_lastIconPath;
  std::vector<std::string> m_iconCandidates;
  std::string m_programResolutionLogKey;
  std::string m_desktopMatchLogKey;

  Slider* m_slider = nullptr;
  Label* m_valueLabel = nullptr;
  Button* m_muteButton = nullptr;
  Button* m_routingButton = nullptr;

  bool m_syncing = false;
  bool m_muted = false;
};
