#pragma once

#include "core/timer_manager.h"
#include "system/easyeffects_service.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class AudioDeviceMenu;
class Button;
class ConfigService;
class Flex;
class Label;
class PipeWireService;
class Select;
class Slider;
struct AudioNode;

// The controls of the default output or input device: device choice, volume, mute and effects profile.
class AudioDeviceCard {
public:
  // `audio` and `easyEffects` are null when PipeWire support could not start.
  AudioDeviceCard(
      AudioEffectsProfileKind kind, PipeWireService* audio, EasyEffectsService* easyEffects,
      const ConfigService& config, AudioDeviceMenu& menu
  );

  std::unique_ptr<Flex> create(float scale, float surfaceOpacity);
  void sync();
  // Commits a pending volume, then forgets the controls. Call while they still exist.
  void onClose();
  bool dragging() const noexcept;

private:
  struct Controls {
    Button* menuButton = nullptr;
    Label* deviceLabel = nullptr;
    Slider* slider = nullptr;
    Label* valueLabel = nullptr;
    Button* muteButton = nullptr;
    Flex* effectsProfileRow = nullptr;
    Select* effectsProfileSelect = nullptr;
  };

  struct PendingVolume {
    std::uint32_t deviceId = 0; // 0 without a default device
    float volume = 0.0F;
  };

  bool isInput() const noexcept { return m_kind == AudioEffectsProfileKind::Input; }
  const AudioNode* defaultDevice() const;
  const std::vector<AudioNode>& devices() const;
  void openMenu(float scale);
  void toggleMute();
  void queueVolume(float value);
  void flushVolume(bool force = false);
  void syncDevice();
  void syncEffectsProfiles();

  AudioEffectsProfileKind m_kind;
  PipeWireService* m_audio;
  EasyEffectsService* m_easyEffects;
  const ConfigService& m_config;
  AudioDeviceMenu& m_menu;

  Controls m_controls;
  bool m_syncing = false;
  std::string m_lastEffectsProfileListKey;

  Timer m_volumeDebounceTimer;
  std::optional<PendingVolume> m_pendingVolume;
  float m_lastSentVolume = -1.0F;
  std::chrono::steady_clock::time_point m_lastCommitAt;
};
