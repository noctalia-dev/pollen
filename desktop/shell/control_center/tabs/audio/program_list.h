#pragma once

#include "core/timer_manager.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class AudioDeviceMenu;
class ConfigService;
class Flex;
class MprisService;
class Node;
class PipeWireService;
class ProgramVolumeRow;
class Renderer;
class ScrollView;

// The scrolling list of application streams, with their volume commits and output routes.
class ProgramVolumeList {
public:
  // `audio` is null when PipeWire support could not start.
  ProgramVolumeList(
      PipeWireService* audio, const MprisService* mpris, const ConfigService& config, AudioDeviceMenu& menu
  );

  std::unique_ptr<ScrollView> create(float scale);
  void sync(Renderer& renderer);
  // Commits a pending volume, then forgets the rows.
  void onClose();

  const ScrollView* scroll() const noexcept { return m_scroll; }
  bool dragging() const noexcept;

private:
  struct PendingVolume {
    std::uint32_t streamId = 0;
    float volume = 0.0F;
  };

  void rebuildRows(Renderer& renderer);
  void syncRows();
  void openRoutingMenu(const Node& anchor, std::uint32_t streamId);
  void queueVolume(std::uint32_t streamId, float value);
  void flushVolume();

  PipeWireService* m_audio;
  const MprisService* m_mpris;
  const ConfigService& m_config;
  AudioDeviceMenu& m_menu;

  float m_scale = 1.0F;
  ScrollView* m_scroll = nullptr;
  Flex* m_list = nullptr;
  std::vector<ProgramVolumeRow*> m_rows;
  std::string m_lastListKey;
  float m_lastSliderMax = -1.0F;

  Timer m_volumeDebounceTimer;
  std::optional<PendingVolume> m_pendingVolume;
};
