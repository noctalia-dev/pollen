#pragma once

#include "pipewire/audio_glyphs.h"
#include "pipewire/pipewire_graph.h"
#include "system/v4l2_camera.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <spa/param/param.h>
#include <string>
#include <unordered_map>
#include <vector>

struct pw_context;
struct pw_core;
struct pw_core_info;
struct pw_loop;
struct pw_registry;
struct spa_hook;
struct spa_dict;
class WirePlumberMixer;

struct AudioNode {
  std::uint32_t id = 0;
  std::uint64_t serial = 0;
  std::string name;
  std::string description;
  std::string applicationName;
  std::string applicationId;
  std::string applicationBinary;
  std::string streamTitle;
  std::string iconName;
  std::string mediaClass; // "Audio/Sink", "Audio/Source", "Stream/Output/Audio"
  // Explicit output route of a program stream (metadata "target.object"): routePinned is set while
  // the stream does not follow the default sink; routeSinkId is the resolved sink node id, or 0 when
  // the pinned target no longer exists.
  bool routePinned = false;
  std::uint32_t routeSinkId = 0;
  float volume = 1.0F;
  std::optional<float> balance;
  bool muted = false;
  std::uint32_t channelCount = 0;
  bool isDefault = false;
  bool available = true; // false for a device whose active route is unavailable (e.g. unplugged HDMI)

  bool operator==(const AudioNode&) const = default;
};

// User-facing label for a sink/source: PipeWire's human-readable node description, falling back to
// the node name.
std::string audioDeviceLabel(const AudioNode& node);

struct AudioState {
  std::vector<AudioNode> sinks;
  std::vector<AudioNode> sources;
  std::vector<AudioNode> programOutputs; // Playback streams and opted-in sinks representing their streams
  std::uint32_t defaultSinkId = 0;
  std::uint32_t defaultSourceId = 0;

  bool operator==(const AudioState&) const = default;
};

enum class PrivacyCaptureKind : std::uint8_t {
  Microphone,
  Camera,
  Screen,
};

struct PrivacyCapture {
  PrivacyCaptureKind kind = PrivacyCaptureKind::Microphone;
  std::uint32_t nodeId = 0;
  std::string appName;

  bool operator==(const PrivacyCapture&) const = default;
};

struct PrivacyState {
  std::vector<PrivacyCapture> captures;

  bool operator==(const PrivacyState&) const = default;
};

class PipeWireService {
public:
  using ChangeCallback = std::function<void()>;
  using VolumePreviewCallback = std::function<void(bool isInput, std::uint32_t id, float volume, bool muted)>;

  PipeWireService();
  ~PipeWireService();

  PipeWireService(const PipeWireService&) = delete;
  PipeWireService& operator=(const PipeWireService&) = delete;

  void setChangeCallback(ChangeCallback callback) { m_changeCallback = std::move(callback); }
  void setVolumePreviewCallback(VolumePreviewCallback callback) { m_volumePreviewCallback = std::move(callback); }

  // WirePlumber mixer used for device volume/mute (keeps pavucontrol/pulse in sync). Writes made
  // before it finishes connecting are queued and flushed on activation.
  void setWirePlumberMixer(WirePlumberMixer* mixer) { m_wpMixer = mixer; }
  void setApplicationVolumeSinks(const std::vector<std::string>& names);

  // Poll integration
  int fd() const noexcept;
  int cameraFd() const noexcept { return m_cameraWatch.fd(); }
  int pollTimeoutMs() const noexcept;
  void dispatch();
  void dispatchCamera();
  pw_core* coreHandle() const noexcept { return m_core; }
  pw_loop* loop() const noexcept { return m_loop; }
  bool serverSupportsPassiveFollow() const noexcept { return m_serverSupportsPassiveFollow; }
  // True once the first sync with the daemon has completed; stays true across reconnects.
  bool hasConnected() const noexcept { return m_hasConnected; }

  // State
  const AudioState& state() const noexcept { return m_state; }
  const PrivacyState& privacyState() const noexcept { return m_privacyState; }
  const AudioNode* defaultSink() const noexcept;
  const AudioNode* defaultSource() const noexcept;

  // Hardware choices are queried on demand by Settings, independently of mixer updates.
  std::vector<pollen::desktop::ipc::audio::Card> audioCards() const;
  pollen::desktop::ipc::audio::Choices portsFor(std::uint32_t nodeId) const;
  bool changeHardware(const pollen::desktop::ipc::audio::HardwareChange& change);

  // Shared by every app's notification sounds and saved by WirePlumber; empty when it is unavailable.
  std::optional<float> systemSoundsVolume() const noexcept { return m_graph.systemSoundsVolume(); }
  bool setSystemSoundsVolume(float volume) { return m_graph.setSystemSoundsVolume(volume); }

  // Control
  bool setSinkBalance(std::uint32_t id, float balance);
  void setSinkVolume(std::uint32_t id, float volume);
  void setSinkMuted(std::uint32_t id, bool muted);
  void setDefaultSink(std::uint32_t id);
  void setSourceVolume(std::uint32_t id, float volume);
  void setSourceMuted(std::uint32_t id, bool muted);
  void setDefaultSource(std::uint32_t id);

  // Convenience (operates on default sink/source)
  void setVolume(float volume);
  void setMuted(bool muted);
  void setMicVolume(float volume);
  void setMicMuted(bool muted);
  void emitVolumePreview(bool isInput, std::uint32_t id, float volume) const;

  // Application volume rows control either a playback stream or its sink. Only streams can move.
  void setProgramOutputVolume(std::uint32_t id, float volume);
  void setProgramOutputMuted(std::uint32_t id, bool muted);
  void moveProgramOutput(std::uint32_t programStreamId, std::uint32_t targetSinkId);

  // Held-key relative step on the default sink/source: `direction` is +1 or -1, clamped to `maxVolume`.
  void stepVolume(float step, float direction, float maxVolume);
  void stepMicVolume(float step, float direction, float maxVolume);

  std::uint64_t changeSerial() const noexcept { return m_changeSerial; }

  // Called from C callbacks in the .cpp - must be public
  void onCoreInfo(const struct pw_core_info* info);
  void onCoreDone(std::uint32_t id, int sequence);
  void onCoreError(std::uint32_t id, int sequence, int result, const char* message);

  // Authoritative device volume/mute from WirePlumber's mixer-api (see setWirePlumberMixer).
  void onMixerVolumeChanged(std::uint32_t id, const MixerLevels& levels);

private:
  [[nodiscard]] bool connectRemote();
  void disconnectRemote(bool notifyState);
  void scheduleReconnect();
  void handleConnectionLoss();
  void announceConnection();

  void drainEvents();
  void rebuildState();
  void requestCameraScan(std::chrono::steady_clock::time_point now);
  void pollCameraApps();
  void setNodeVolume(std::uint32_t id, float volume);
  void setNodeMuted(std::uint32_t id, bool muted);

  // Target volume for one relative-adjust event: current + base step for a tap, or a
  // repeat-rate-independent velocity ramp accumulated on a gesture-local target while held.
  // `gesture` identifies the control and direction (e.g. sink-up vs mic-down) so switching gesture
  // restarts the ramp from `current`.
  float relativeAdjustTarget(int gesture, float baseStep, float direction, float current, float maxVolume);
  struct RelativeAdjust {
    std::chrono::steady_clock::time_point lastAt;
    float target = 0.0F;
    int gesture = 0;
  };
  RelativeAdjust m_relativeAdjust;
  void setDefaultNode(std::uint32_t id, const char* key);

  // Writes a node's volume directly (device nodes via mixer-api, program streams via SPA props) and
  // optimistically updates local state. Returns true if the local volume changed.
  bool applyNodeVolume(std::uint32_t id, float volume);

  std::unordered_map<std::string, float> m_userAppVolumes;

  pw_loop* m_loop = nullptr;
  pw_context* m_context = nullptr;
  pw_core* m_core = nullptr;

  // Listener hooks (must outlive the objects they listen to)
  spa_hook* m_coreListener = nullptr;

  std::string m_serverVersion;
  bool m_serverSupportsPassiveFollow = false;
  int m_initialSyncSequence = -1;
  bool m_drainingEvents = false;
  bool m_rebuildPending = false;
  bool m_connectionLossPending = false;
  bool m_connectionAnnouncementPending = false;
  bool m_reconnecting = false;
  bool m_hasConnected = false;
  std::chrono::steady_clock::time_point m_reconnectAt;
  std::chrono::milliseconds m_reconnectDelay{250};

  PipeWireGraph m_graph{[this] { rebuildState(); }};
  AudioState m_state;
  PrivacyState m_privacyState;
  // Direct V4L2 camera users, sorted. Only users that held a device for the hold time are listed.
  std::vector<std::string> m_cameraApps;
  struct PendingCameraApp {
    std::string app;
    std::chrono::steady_clock::time_point firstSeen;
  };
  // Users seen by a scan but not yet held long enough to be reported.
  std::vector<PendingCameraApp> m_cameraPending;
  V4l2CameraWatch m_cameraWatch;
  std::future<std::vector<std::string>> m_cameraScan;
  // Next scan start or completion check; empty while idle so the camera never wakes the loop.
  std::optional<std::chrono::steady_clock::time_point> m_cameraScanAt;
  // Set when the camera nodes changed during an in-flight scan, whose result may be stale.
  bool m_cameraRescan = false;
  ChangeCallback m_changeCallback;
  VolumePreviewCallback m_volumePreviewCallback;
  WirePlumberMixer* m_wpMixer = nullptr;
  std::uint64_t m_changeSerial = 0;

  void emitChanged();
};
