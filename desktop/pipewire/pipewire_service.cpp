#include "pipewire/pipewire_service.h"

#include "core/log.h"
#include "pipewire/audio_media_class.h"
#include "pipewire/audio_route_selection.h"
#include "pipewire/pipewire_context.h"
#include "pipewire/pipewire_error.h"
#include "pipewire/pipewire_props.h"
#include "pipewire/pipewire_state.h"
#include "pipewire/privacy_capture_classification.h"
#include "pipewire/wireplumber_mixer.h"
#include "system/v4l2_camera.h"
#include "util/string_utils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <climits>
#include <cmath>
#include <concepts>
#include <cstring>
#include <memory>
#include <optional>
#include <pipewire/device.h>
#include <pipewire/extensions/metadata.h>
#include <pipewire/keys.h>
#include <pipewire/pipewire.h>
#include <ranges>
#include <spa/param/param.h>
#include <spa/param/props.h>
#include <spa/param/route.h>
#include <spa/pod/builder.h>
#include <spa/pod/iter.h>
#include <spa/pod/parser.h>
#include <spa/utils/defs.h>
#include <spa/utils/result.h>
#include <spa/utils/type.h>
#include <string>
#include <string_view>
#include <tuple>

// SPA's parse/build macros (spa_pod_parse_object, spa_pod_builder_add_object) expand to GNU
// statement expressions in this file; Clang reports them under -Wpedantic, GCC does not.
#ifdef __clang__
#pragma clang diagnostic ignored "-Wgnu-statement-expression-from-macro-expansion"
#endif

namespace {

  // Volume change thresholds.
  constexpr auto kVolumeChangeEpsilon = 0.0001F;

  // Held-key relative adjustment: accumulate a gesture-local target so async read-back echoes
  // can't rubber-band the ramp; a gap past the window or a direction change restarts the gesture.
  constexpr auto kVolumeHoldWindow = std::chrono::milliseconds(800);
  constexpr auto kVolumeHoldMinIpcInterval = std::chrono::milliseconds(50);

  constexpr auto kReconnectInitialDelay = std::chrono::milliseconds(250);
  constexpr auto kReconnectMaxDelay = std::chrono::seconds(5);
  // Camera node opens and closes come in bursts (browsers probe every device), and procfs may not
  // list the new descriptor yet when IN_OPEN arrives, so scans run once the burst has settled.
  constexpr auto kCameraScanDelay = std::chrono::milliseconds(500);
  constexpr auto kCameraScanCheckInterval = std::chrono::milliseconds(50);
  // Applications such as Discord briefly open every camera to query its capabilities. A direct
  // V4L2 user is reported only once it has held the device this long, so probes never show.
  constexpr auto kCameraHoldTime = std::chrono::seconds(3);

  // Milliseconds until deadline, rounded up and clamped to [0, INT_MAX].
  int pollMsUntil(std::chrono::steady_clock::time_point deadline, std::chrono::steady_clock::time_point now) noexcept {
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now);
    return static_cast<int>(
        std::clamp(remaining, std::chrono::milliseconds::zero(), std::chrono::milliseconds{INT_MAX}).count()
    );
  }

  bool pipeWireVersionSupportsPassiveFollow(std::string_view version) {
    const auto majorEnd = version.find('.');
    if (majorEnd == std::string_view::npos) {
      return false;
    }

    std::uint32_t major = 0;
    const auto* const begin = version.data();
    const auto* const majorEndPtr = begin + majorEnd;
    const auto [majorPtr, majorError] = std::from_chars(begin, majorEndPtr, major);
    if (majorError != std::errc{} || majorPtr != majorEndPtr) {
      return false;
    }

    std::uint32_t minor = 0;
    const auto* const minorBegin = majorEndPtr + 1;
    const auto* const end = begin + version.size();
    const auto [minorPtr, minorError] = std::from_chars(minorBegin, end, minor);
    if (minorError != std::errc{} || minorPtr == minorBegin) {
      return false;
    }

    return major > 1 || (major == 1 && minor >= 7);
  }

  void onCoreInfo(void* data, const pw_core_info* info) {
    auto* svc = static_cast<PipeWireService*>(data);
    svc->onCoreInfo(info);
  }
  void onCoreDone(void* data, std::uint32_t id, int sequence) {
    auto* svc = static_cast<PipeWireService*>(data);
    svc->onCoreDone(id, sequence);
  }
  void onCoreError(void* data, std::uint32_t id, int sequence, int result, const char* message) {
    auto* svc = static_cast<PipeWireService*>(data);
    svc->onCoreError(id, sequence, result, message);
  }

  const pw_core_events kCoreEvents = {
      .version = PW_VERSION_CORE_EVENTS,
      .info = onCoreInfo,
      .done = onCoreDone,
      .error = onCoreError,
  };

  constexpr Logger kLog("pipewire");

} // namespace

PipeWireService::PipeWireService() {
  pw_init(nullptr, nullptr);

  m_loop = pw_loop_new(nullptr);
  if (m_loop == nullptr) {
    throw std::runtime_error("pipewire: failed to create loop");
  }

  m_context = pw_context_new(
      m_loop,
      pw_properties_new(
          pollen::desktop::pipewire::kContextRtModuleKey, pollen::desktop::pipewire::kContextRtModuleDisabled, nullptr
      ),
      0
  );
  if (m_context == nullptr) {
    pw_loop_destroy(m_loop);
    throw std::runtime_error("pipewire: failed to create context");
  }

  pw_loop_enter(m_loop);
  // Applications may already hold a camera open before the shell starts.
  m_cameraScanAt = std::chrono::steady_clock::now();
  if (!connectRemote()) {
    kLog.warn("PipeWire daemon unavailable at startup; retrying in the background");
    scheduleReconnect();
  }
}

PipeWireService::~PipeWireService() {
  if (m_cameraScan.valid()) {
    m_cameraScan.wait();
  }
  disconnectRemote(false);
  if (m_context != nullptr) {
    pw_context_destroy(m_context);
  }
  if (m_loop != nullptr) {
    pw_loop_leave(m_loop);
    pw_loop_destroy(m_loop);
  }

  pw_deinit();
}

bool PipeWireService::connectRemote() {
  if (m_core != nullptr || m_context == nullptr || m_loop == nullptr) {
    return m_core != nullptr;
  }

  m_connectionLossPending = false;
  m_serverVersion.clear();
  m_serverSupportsPassiveFollow = false;
  m_initialSyncSequence = -1;
  m_reconnecting = m_hasConnected;
  m_connectionAnnouncementPending = true;

  m_core = pw_context_connect(m_context, nullptr, 0);
  if (m_core == nullptr) {
    return false;
  }

  m_coreListener = new spa_hook{};
  spa_zero(*m_coreListener);
  pw_core_add_listener(m_core, m_coreListener, &kCoreEvents, this);

  if (!m_graph.attach(m_core)) {
    disconnectRemote(false);
    return false;
  }

  m_initialSyncSequence = pw_core_sync(m_core, PW_ID_CORE, 0);
  if (m_initialSyncSequence < 0) {
    disconnectRemote(true);
    return false;
  }

  m_reconnectAt = {};
  m_reconnectDelay = kReconnectInitialDelay;

  drainEvents();
  if (m_connectionLossPending) {
    disconnectRemote(true);
    return false;
  }
  rebuildState();
  return true;
}

void PipeWireService::disconnectRemote(bool notifyState) {
  m_initialSyncSequence = -1;
  m_graph.detach();

  if (notifyState) {
    rebuildState();
  } else {
    m_state = {};
    m_privacyState = {};
  }

  if (m_coreListener != nullptr) {
    spa_hook_remove(m_coreListener);
    delete m_coreListener;
    m_coreListener = nullptr;
  }
  if (m_core != nullptr) {
    pw_core_disconnect(m_core);
    m_core = nullptr;
  }

  m_serverVersion.clear();
  m_serverSupportsPassiveFollow = false;
  m_connectionLossPending = false;
  m_connectionAnnouncementPending = false;
}

void PipeWireService::onCoreInfo(const pw_core_info* info) {
  if (info == nullptr || info->version == nullptr) {
    kLog.warn("received PipeWire core info without a version");
    return;
  }
  m_serverVersion = info->version;
  m_serverSupportsPassiveFollow = pipeWireVersionSupportsPassiveFollow(m_serverVersion);
}

void PipeWireService::onCoreDone(std::uint32_t id, int sequence) {
  if (id != PW_ID_CORE) {
    return;
  }
  m_graph.finishCardQueries(sequence);
  if (sequence == m_initialSyncSequence) {
    m_graph.enumDefaultAudioDeviceParams();
    announceConnection();
  }
}

void PipeWireService::announceConnection() {
  if (!m_connectionAnnouncementPending) {
    return;
  }
  m_connectionAnnouncementPending = false;
  m_hasConnected = true;

  if (m_serverVersion.empty()) {
    kLog.warn("daemon version unavailable; using node.passive=true for the spectrum stream");
  } else if (m_reconnecting) {
    kLog.info("reconnected to daemon {}", m_serverVersion);
  } else {
    kLog.info("connected to daemon {} (client library {})", m_serverVersion, pw_get_library_version());
  }
  // hasConnected() turns true here even when no node changed.
  emitChanged();
}

void PipeWireService::onCoreError(std::uint32_t id, int sequence, int result, const char* message) {
  const char* const detail = message != nullptr ? message : "unknown";
  switch (pollen::desktop::pipewire::classifyError(id, result)) {
  case pollen::desktop::pipewire::ErrorDisposition::Reconnect:
    kLog.warn("core connection error seq={} result={} ({}): {}", sequence, result, spa_strerror(result), detail);
    m_connectionLossPending = true;
    return;
  case pollen::desktop::pipewire::ErrorDisposition::StaleObject:
    kLog.debug("request target {} seq={} no longer available: {}", id, sequence, detail);
    return;
  case pollen::desktop::pipewire::ErrorDisposition::Report:
    break;
  }

  kLog.warn("PipeWire error id={} seq={} result={} ({}): {}", id, sequence, result, spa_strerror(result), detail);
}

int PipeWireService::fd() const noexcept {
  if (m_loop == nullptr || m_core == nullptr) {
    return -1;
  }
  auto* loop = m_loop;
  return pw_loop_get_fd(loop);
}

int PipeWireService::pollTimeoutMs() const noexcept {
  const auto now = std::chrono::steady_clock::now();
  int timeout = m_cameraScanAt.has_value() ? pollMsUntil(*m_cameraScanAt, now) : -1;
  if (m_core == nullptr && m_reconnectAt.time_since_epoch().count() != 0) {
    const int reconnect = pollMsUntil(m_reconnectAt, now);
    timeout = timeout < 0 ? reconnect : std::min(timeout, reconnect);
  }
  return timeout;
}

void PipeWireService::dispatchCamera() {
  if (m_cameraWatch.drain()) {
    requestCameraScan(std::chrono::steady_clock::now());
  }
}

void PipeWireService::requestCameraScan(std::chrono::steady_clock::time_point now) {
  if (m_cameraScan.valid()) {
    m_cameraRescan = true;
    return;
  }
  // Never postpone an existing deadline, so a continuous event stream cannot delay the scan
  // forever, but pull a later hold confirmation forward so a quick close is not missed.
  const auto deadline = now + kCameraScanDelay;
  if (!m_cameraScanAt.has_value() || deadline < *m_cameraScanAt) {
    m_cameraScanAt = deadline;
  }
}

void PipeWireService::pollCameraApps() {
  const auto now = std::chrono::steady_clock::now();
  if (!m_cameraScanAt.has_value() || now < *m_cameraScanAt) {
    return;
  }

  if (!m_cameraScan.valid()) {
    try {
      m_cameraScan = std::async(std::launch::async, [] { return v4l2CameraApps(); });
      m_cameraScanAt = now + kCameraScanCheckInterval;
    } catch (const std::exception& e) {
      kLog.warn("could not start camera scan: {}", e.what());
      m_cameraScanAt.reset();
    }
    return;
  }
  if (m_cameraScan.wait_for(std::chrono::milliseconds::zero()) != std::future_status::ready) {
    m_cameraScanAt = now + kCameraScanCheckInterval;
    return;
  }

  // Schedule the follow-up before rebuildState so a change callback sees consistent scan state.
  m_cameraScanAt.reset();
  if (m_cameraRescan) {
    m_cameraRescan = false;
    m_cameraScanAt = now + kCameraScanDelay;
  }
  try {
    auto apps = m_cameraScan.get();
    std::vector<std::string> confirmed;
    std::vector<PendingCameraApp> pending;
    for (auto& app : apps) {
      if (std::ranges::binary_search(m_cameraApps, app)) {
        confirmed.push_back(std::move(app));
        continue;
      }
      // Pending users missing from this scan are dropped, so a reopen starts a new hold.
      const auto it = std::ranges::find(m_cameraPending, app, &PendingCameraApp::app);
      const auto firstSeen = it != m_cameraPending.end() ? it->firstSeen : now;
      if (now - firstSeen >= kCameraHoldTime) {
        confirmed.push_back(std::move(app));
      } else {
        const auto confirmAt = firstSeen + kCameraHoldTime;
        if (!m_cameraScanAt.has_value() || confirmAt < *m_cameraScanAt) {
          m_cameraScanAt = confirmAt;
        }
        pending.push_back({.app = std::move(app), .firstSeen = firstSeen});
      }
    }
    m_cameraPending = std::move(pending);
    if (confirmed != m_cameraApps) {
      m_cameraApps = std::move(confirmed);
      rebuildState();
    }
  } catch (const std::exception& e) {
    kLog.warn("camera scan failed: {}", e.what());
  }
}

void PipeWireService::dispatch() {
  pollCameraApps();
  if (m_loop == nullptr) {
    return;
  }

  if (m_core == nullptr) {
    if (m_reconnectAt.time_since_epoch().count() != 0
        && std::chrono::steady_clock::now() >= m_reconnectAt
        && !connectRemote()) {
      scheduleReconnect();
    }

    return;
  }

  drainEvents();
  if (!m_connectionLossPending && m_graph.takePendingDeviceParamsEnum()) {
    m_graph.enumDefaultAudioDeviceParams();
    drainEvents();
  }
  if (m_connectionLossPending) {
    handleConnectionLoss();
  } else if (m_rebuildPending) {
    rebuildState();
  }
}

void PipeWireService::drainEvents() {
  // A paused format probe can briefly report RUNNING before the next event in the same batch.
  // Publish the settled graph once, without delaying short recordings with a timer.
  m_drainingEvents = true;
  int result = 0;
  do {
    result = pw_loop_iterate(m_loop, 0);
  } while (result > 0 && !m_connectionLossPending);
  if (result < 0 && result != -EINTR) {
    kLog.warn("PipeWire dispatch failed: {}", spa_strerror(result));
    m_connectionLossPending = true;
  }
  m_drainingEvents = false;
}

void PipeWireService::scheduleReconnect() {
  m_reconnectAt = std::chrono::steady_clock::now() + m_reconnectDelay;
  kLog.info("retrying PipeWire connection in {}ms", m_reconnectDelay.count());
  m_reconnectDelay =
      std::min(m_reconnectDelay * 2, std::chrono::duration_cast<std::chrono::milliseconds>(kReconnectMaxDelay));
}

void PipeWireService::handleConnectionLoss() {
  kLog.warn("PipeWire connection lost; audio devices will be unavailable until reconnection");
  disconnectRemote(true);
  scheduleReconnect();
}

const AudioNode* PipeWireService::defaultSink() const noexcept {
  for (const auto& sink : m_state.sinks) {
    if (sink.isDefault) {
      return &sink;
    }
  }
  return nullptr;
}

const AudioNode* PipeWireService::defaultSource() const noexcept {
  for (const auto& source : m_state.sources) {
    if (source.isDefault) {
      return &source;
    }
  }
  return nullptr;
}

void PipeWireService::onMixerVolumeChanged(std::uint32_t id, const MixerLevels& levels) {
  m_graph.onMixerVolumeChanged(id, levels);
}

void PipeWireService::setApplicationVolumeSinks(const std::vector<std::string>& names) {
  if (m_graph.setApplicationVolumeSinks(names)) {
    rebuildState();
  }
}

void PipeWireService::rebuildState() {
  if (m_drainingEvents) {
    m_rebuildPending = true;
    return;
  }
  m_rebuildPending = false;

  AudioState next;
  PrivacyState nextPrivacy;
  pipewire_state::buildState(
      {
          .nodes = m_graph.nodes(),
          .devices = m_graph.devices(),
          .links = m_graph.links(),
          .metadataTargetObjects = m_graph.metadataTargetObjects(),
          .defaultSinkName = m_graph.defaultSinkName(),
          .defaultSourceName = m_graph.defaultSourceName(),
          .applicationVolumeSinks = m_graph.applicationVolumeSinks(),
          .cameraApps = m_cameraApps,
      },
      next, nextPrivacy
  );
  if (next == m_state && nextPrivacy == m_privacyState) {
    return;
  }

  m_state = std::move(next);
  m_privacyState = std::move(nextPrivacy);
  ++m_changeSerial;
  emitChanged();
}

bool PipeWireService::applyNodeVolume(std::uint32_t id, float volume) {
  auto it = m_graph.nodes().find(id);
  if (it == m_graph.nodes().end()) {
    return false;
  }

  auto& nd = *it->second;
  if (nd.proxy == nullptr) {
    return false;
  }

  volume = std::clamp(volume, 0.0F, 1.5F);

  // Device nodes go through WirePlumber's mixer-api so the change lands where pipewire-pulse /
  // pavucontrol read it. A raw node/route write bypasses that and desyncs pavucontrol; see
  // project_volume_wireplumber_authority. The mixer queues writes until it is ready, then echoes the
  // committed value back through onMixerVolumeChanged.
  const bool isDeviceNode = nd.mediaClass == "Audio/Sink" || nd.mediaClass == "Audio/Source";
  if (isDeviceNode) {
    if (std::abs(nd.volume - volume) >= kVolumeChangeEpsilon) {
      if (m_wpMixer != nullptr) {
        if (nd.balance && *nd.balance != 0.F && m_wpMixer->ready()) {
          if (!m_wpMixer->setStereoVolume(id, StereoLevels::fromBalance(volume, *nd.balance))) {
            kLog.warn("failed to set stereo volume on node {}", id);
            return false;
          }
        } else {
          m_wpMixer->setVolume(id, volume);
        }
      }
      nd.volume = volume;
      return true;
    }
    return false;
  }

  // Program streams write SPA props directly; note the write so stale echoes are rejected until the
  // daemon confirms.
  PipeWireGraph::noteVolumeWritten(nd, volume);

  // Convert linear volume to cubic (PipeWire native)
  float cubic = volume * volume * volume;

  std::uint32_t nChannels = nd.channelCount > 0 ? nd.channelCount : 2;
  std::vector<float> volumes(nChannels, cubic);

  std::uint8_t buffer[1024];
  spa_pod_builder builder;
  spa_pod_builder_init(&builder, buffer, sizeof(buffer));

  spa_pod_frame frame;
  spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
  spa_pod_builder_prop(&builder, SPA_PROP_channelVolumes, 0);
  spa_pod_builder_array(&builder, sizeof(float), SPA_TYPE_Float, nChannels, volumes.data());
  auto* pod = static_cast<spa_pod*>(spa_pod_builder_pop(&builder, &frame));

  pw_node_set_param(nd.proxy, SPA_PARAM_Props, 0, pod);

  // Apply optimistic local state while PipeWire publishes props.
  if (std::abs(nd.volume - volume) >= kVolumeChangeEpsilon) {
    nd.volume = volume;
    return true;
  }
  return false;
}

float PipeWireService::relativeAdjustTarget(
    int gesture, float baseStep, float direction, float current, float maxVolume
) {
  const auto now = std::chrono::steady_clock::now();
  const bool held = m_relativeAdjust.gesture == gesture && (now - m_relativeAdjust.lastAt) <= kVolumeHoldWindow;

  if (held && (now - m_relativeAdjust.lastAt) < kVolumeHoldMinIpcInterval) {
    return m_relativeAdjust.target;
  }

  m_relativeAdjust.gesture = gesture;
  m_relativeAdjust.lastAt = now;

  if (!held) {
    // Isolated tap or new gesture: a fixed, granular step from the live volume.
    m_relativeAdjust.target = std::clamp(current + direction * baseStep, 0.0F, maxVolume);
    return m_relativeAdjust.target;
  }

  // Held: advance the gesture-local target by a flat baseStep on every event, relying on
  // the gesture-local target accumulator to bypass asynchronous read-back echoes.
  m_relativeAdjust.target = std::clamp(m_relativeAdjust.target + direction * baseStep, 0.0F, maxVolume);
  return m_relativeAdjust.target;
}

void PipeWireService::setNodeVolume(std::uint32_t id, float volume) {
  auto it = m_graph.nodes().find(id);
  if (it == m_graph.nodes().end()) {
    return;
  }

  if (it->second->proxy == nullptr) {
    return;
  }

  const float clamped = std::clamp(volume, 0.0F, 1.5F);

  const std::string& appBinary = it->second->applicationBinary;
  if (!appBinary.empty()) {
    m_userAppVolumes[appBinary] = clamped;
  }

  if (applyNodeVolume(id, clamped)) {
    rebuildState();
  }
}

void PipeWireService::setNodeMuted(std::uint32_t id, bool muted) {
  auto it = m_graph.nodes().find(id);
  if (it == m_graph.nodes().end()) {
    return;
  }

  auto& nd = *it->second;
  if (nd.proxy == nullptr) {
    return;
  }

  // Device nodes go through WirePlumber's mixer-api to keep pipewire-pulse / pavucontrol in sync.
  // Route-less virtual sources (e.g. EasyEffects) are captured from monitor ports, which ignore the
  // SPA_PROP_mute that mixer-api writes, so they also need SPA_PROP_monitorMute to stop capture.
  const bool isDeviceNode = nd.mediaClass == "Audio/Sink" || nd.mediaClass == "Audio/Source";
  const bool isRoutelessSource = nd.mediaClass == "Audio/Source" && !nd.hasRoute;
  if (isDeviceNode && m_wpMixer != nullptr) {
    m_wpMixer->setMuted(id, muted);
    if (isRoutelessSource) {
      std::uint8_t monitorBuffer[128];
      spa_pod_builder monitorBuilder;
      spa_pod_builder_init(&monitorBuilder, monitorBuffer, sizeof(monitorBuffer));
      auto* monitorPod = static_cast<spa_pod*>(spa_pod_builder_add_object(
          &monitorBuilder, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props, SPA_PROP_monitorMute, SPA_POD_Bool(muted)
      ));
      pw_node_set_param(nd.proxy, SPA_PARAM_Props, 0, monitorPod);
      nd.monitorMute = muted;
    }
    const bool before = nd.muted;
    nd.swMute = muted;
    m_graph.recomputeEffectiveMute(nd);
    if (before != nd.muted) {
      if (id == m_state.defaultSinkId && m_state.defaultSinkId != 0) {
        emitVolumePreview(false, id, nd.volume);
      } else if (id == m_state.defaultSourceId && m_state.defaultSourceId != 0) {
        emitVolumePreview(true, id, nd.volume);
      }
      rebuildState();
    }
    return;
  }

  // Program streams, and device nodes for immediate local/UI consistency.
  if (nd.hasRoute && nd.routeIndex >= 0) {
    std::uint8_t routeBuffer[512];
    spa_pod_builder routeBuilder;
    spa_pod_builder_init(&routeBuilder, routeBuffer, sizeof(routeBuffer));

    spa_pod_frame routeFrame;
    spa_pod_builder_push_object(&routeBuilder, &routeFrame, SPA_TYPE_OBJECT_ParamRoute, SPA_PARAM_Route);
    spa_pod_builder_prop(&routeBuilder, SPA_PARAM_ROUTE_index, 0);
    spa_pod_builder_int(&routeBuilder, nd.routeIndex);
    spa_pod_builder_prop(&routeBuilder, SPA_PARAM_ROUTE_direction, 0);
    spa_pod_builder_id(&routeBuilder, nd.routeDirection);
    spa_pod_builder_prop(&routeBuilder, SPA_PARAM_ROUTE_device, 0);
    spa_pod_builder_int(&routeBuilder, nd.routeDevice);
    spa_pod_builder_prop(&routeBuilder, SPA_PARAM_ROUTE_props, 0);
    spa_pod_frame routePropsFrame;
    spa_pod_builder_push_object(&routeBuilder, &routePropsFrame, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
    spa_pod_builder_prop(&routeBuilder, SPA_PROP_mute, 0);
    spa_pod_builder_bool(&routeBuilder, muted);
    spa_pod_builder_pop(&routeBuilder, &routePropsFrame);
    spa_pod_builder_prop(&routeBuilder, SPA_PARAM_ROUTE_save, 0);
    spa_pod_builder_bool(&routeBuilder, true);
    auto* routePod = static_cast<spa_pod*>(spa_pod_builder_pop(&routeBuilder, &routeFrame));
    pw_node_set_param(nd.proxy, SPA_PARAM_Route, 0, routePod);
  }

  std::uint8_t buffer[256];
  spa_pod_builder builder;
  spa_pod_builder_init(&builder, buffer, sizeof(buffer));

  spa_pod_frame frame;
  spa_pod_builder_push_object(&builder, &frame, SPA_TYPE_OBJECT_Props, SPA_PARAM_Props);
  spa_pod_builder_prop(&builder, SPA_PROP_mute, 0);
  spa_pod_builder_bool(&builder, muted);
  if (isRoutelessSource) {
    spa_pod_builder_prop(&builder, SPA_PROP_monitorMute, 0);
    spa_pod_builder_bool(&builder, muted);
  }
  auto* pod = static_cast<spa_pod*>(spa_pod_builder_pop(&builder, &frame));

  pw_node_set_param(nd.proxy, SPA_PARAM_Props, 0, pod);

  const bool before = nd.muted;
  nd.swMute = muted;
  if (isRoutelessSource) {
    nd.monitorMute = muted;
  }
  if (nd.hasRoute && nd.routeIndex >= 0) {
    nd.nodeRouteMute = muted;
  }
  m_graph.recomputeEffectiveMute(nd);
  if (before != nd.muted) {
    if (id == m_state.defaultSinkId && m_state.defaultSinkId != 0) {
      emitVolumePreview(false, id, nd.volume);
    } else if (id == m_state.defaultSourceId && m_state.defaultSourceId != 0) {
      emitVolumePreview(true, id, nd.volume);
    }
    rebuildState();
  }
}

std::vector<pollen::desktop::ipc::audio::Card> PipeWireService::audioCards() const {
  std::vector<pollen::desktop::ipc::audio::Card> cards;
  for (const auto& [id, device] : m_graph.devices()) {
    if (const auto* card = device.card.profiles()) {
      cards.push_back(*card);
    }
  }
  std::ranges::sort(cards, [](const auto& a, const auto& b) {
    return std::tie(a.label, a.serial) < std::tie(b.label, b.serial);
  });
  return cards;
}

pollen::desktop::ipc::audio::Choices PipeWireService::portsFor(std::uint32_t nodeId) const {
  const auto node = m_graph.nodes().find(nodeId);
  if (node != m_graph.nodes().end()) {
    const auto device = m_graph.devices().find(node->second->deviceId);
    if (device != m_graph.devices().end()) {
      return device->second.card.ports(*node->second, device->second.routes);
    }
  }
  return {};
}

bool PipeWireService::changeHardware(const pollen::desktop::ipc::audio::HardwareChange& change) {
  if (change.selector == pollen::desktop::ipc::audio::Selector::Profile) {
    for (const auto& [id, device] : m_graph.devices()) {
      const auto* card = device.card.profiles();
      if (card && card->serial == change.serial) {
        return device.card.setProfile(device.proxy, change);
      }
    }
    return false;
  }
  for (const auto id : {m_state.defaultSinkId, m_state.defaultSourceId}) {
    const auto node = m_graph.nodes().find(id);
    if (node == m_graph.nodes().end() || node->second->serial != change.serial) {
      continue;
    }
    const auto device = m_graph.devices().find(node->second->deviceId);
    if (device != m_graph.devices().end()) {
      const auto& dev = device->second;
      return dev.card.setPort(dev.proxy, *node->second, dev.routes, change);
    }
  }
  return false;
}

bool PipeWireService::setSinkBalance(std::uint32_t id, float balance) {
  const auto it = m_graph.nodes().find(id);
  if (!m_wpMixer || it == m_graph.nodes().end() || id != m_state.defaultSinkId) {
    return false;
  }
  auto& node = *it->second;
  if (!node.balance || !m_wpMixer->setStereoVolume(id, StereoLevels::fromBalance(node.volume, balance))) {
    return false;
  }
  node.balance = balance;
  rebuildState();
  return true;
}

void PipeWireService::setSinkVolume(std::uint32_t id, float volume) {
  setNodeVolume(id, volume);
  if (id == m_state.defaultSinkId && m_state.defaultSinkId != 0) {
    emitVolumePreview(false, id, volume);
  }
}
void PipeWireService::setSinkMuted(std::uint32_t id, bool muted) { setNodeMuted(id, muted); }
void PipeWireService::setDefaultSink(std::uint32_t id) { setDefaultNode(id, "default.audio.sink"); }
void PipeWireService::setSourceVolume(std::uint32_t id, float volume) {
  setNodeVolume(id, volume);
  if (id == m_state.defaultSourceId && m_state.defaultSourceId != 0) {
    emitVolumePreview(true, id, volume);
  }
}
void PipeWireService::setSourceMuted(std::uint32_t id, bool muted) { setNodeMuted(id, muted); }
void PipeWireService::setDefaultSource(std::uint32_t id) { setDefaultNode(id, "default.audio.source"); }

// A pending slider write can outlive a grouped row when its sink becomes shared.
void PipeWireService::setProgramOutputVolume(std::uint32_t id, float volume) {
  if (std::ranges::contains(m_state.programOutputs, id, &AudioNode::id)) {
    setNodeVolume(id, volume);
  }
}

void PipeWireService::setProgramOutputMuted(std::uint32_t id, bool muted) {
  if (std::ranges::contains(m_state.programOutputs, id, &AudioNode::id)) {
    setNodeMuted(id, muted);
  }
}

void PipeWireService::setDefaultNode(std::uint32_t id, const char* key) {
  const auto it = m_graph.nodes().find(id);
  if (it == m_graph.nodes().end() || key == nullptr) {
    return;
  }

  if (m_wpMixer == nullptr) {
    kLog.warn("unable to set {} - WirePlumber unavailable", key);
    return;
  }

  // Selects the configured default through default-nodes-api (what `wpctl set-default` does): applied
  // live and persisted across reboots, with no subprocess. The mixer resolves media.class/node.name.
  if (std::strcmp(key, "default.audio.sink") == 0) {
    m_graph.setDefaultNodeName(true, it->second->name);
  } else if (std::strcmp(key, "default.audio.source") == 0) {
    m_graph.setDefaultNodeName(false, it->second->name);
  } else {
    kLog.warn("unable to set unknown default key {}", key);
    return;
  }

  m_wpMixer->setDefaultNode(id);
  rebuildState();
}

void PipeWireService::setVolume(float volume) {
  const auto* sink = defaultSink();
  if (sink == nullptr) {
    return;
  }
  const std::uint32_t sinkId = sink->id;
  volume = std::clamp(volume, 0.0F, 1.5F);
  setNodeVolume(sinkId, volume);
  emitVolumePreview(false, sinkId, volume);
}

void PipeWireService::setMuted(bool muted) {
  const auto* sink = defaultSink();
  if (sink == nullptr) {
    return;
  }
  const std::uint32_t sinkId = sink->id;
  const float previewVolume = sink->volume;
  setNodeMuted(sinkId, muted);
  emitVolumePreview(false, sinkId, previewVolume);
}

void PipeWireService::setMicVolume(float volume) {
  const auto* source = defaultSource();
  if (source == nullptr) {
    return;
  }
  const std::uint32_t sourceId = source->id;
  volume = std::clamp(volume, 0.0F, 1.5F);
  setNodeVolume(sourceId, volume);
  emitVolumePreview(true, sourceId, volume);
}

void PipeWireService::setMicMuted(bool muted) {
  const auto* source = defaultSource();
  if (source == nullptr) {
    return;
  }
  const std::uint32_t sourceId = source->id;
  const float previewVolume = source->volume;
  setNodeMuted(sourceId, muted);
  emitVolumePreview(true, sourceId, previewVolume);
}

void PipeWireService::emitVolumePreview(bool isInput, std::uint32_t id, float volume) const {
  if (!m_volumePreviewCallback) {
    return;
  }
  const auto it = m_graph.nodes().find(id);
  const bool muted = (it != m_graph.nodes().end()) ? it->second->muted : false;
  m_volumePreviewCallback(isInput, id, std::clamp(volume, 0.0F, 1.5F), muted);
}

void PipeWireService::emitChanged() {
  if (m_changeCallback) {
    m_changeCallback();
  }
}

void PipeWireService::moveProgramOutput(std::uint32_t programStreamId, std::uint32_t targetSinkId) {
  if (m_graph.defaultMetadata() == nullptr) {
    kLog.warn("moveProgramOutput: default metadata not available");
    return;
  }

  const auto stream = std::ranges::find(m_state.programOutputs, programStreamId, &AudioNode::id);
  if (stream == m_state.programOutputs.end() || !pipewire_state::isProgramStreamClass(stream->mediaClass)) {
    kLog.warn("moveProgramOutput: unknown program stream id {}", programStreamId);
    return;
  }

  // pipewire-pulse writes the deprecated target.node (an object.id) next to target.object whenever a
  // Pulse client moves a stream. target.object wins while it is set, so a leftover target.node would
  // silently re-pin the stream the moment the route is cleared: drop it either way.
  const auto clearProperty = [this, programStreamId](const char* key) {
    const int ret = pw_metadata_set_property(m_graph.defaultMetadata(), programStreamId, key, nullptr, nullptr);
    if (ret < 0) {
      kLog.warn("moveProgramOutput: failed to clear {} for stream {} ({})", key, programStreamId, ret);
    }
  };

  if (targetSinkId == 0) {
    clearProperty(PW_KEY_TARGET_OBJECT);
    clearProperty(kMetadataTargetNodeKey);
    return;
  }

  const auto sinkIt = m_graph.nodes().find(targetSinkId);
  if (sinkIt == m_graph.nodes().end()) {
    kLog.warn("moveProgramOutput: unknown target sink id {}", targetSinkId);
    return;
  }
  if (sinkIt->second->serial == 0) {
    kLog.warn("moveProgramOutput: sink {} has no object.serial", targetSinkId);
    return;
  }

  const std::string serial = std::to_string(sinkIt->second->serial);
  const int ret = pw_metadata_set_property(
      m_graph.defaultMetadata(), programStreamId, PW_KEY_TARGET_OBJECT, "Spa:Id", serial.c_str()
  );
  if (ret < 0) {
    kLog.warn("moveProgramOutput: failed to move stream {} to sink {} ({})", programStreamId, targetSinkId, ret);
    return;
  }
  clearProperty(kMetadataTargetNodeKey);
}

void PipeWireService::stepVolume(float step, float direction, float maxVolume) {
  if (const auto* sink = defaultSink(); sink != nullptr) {
    setVolume(relativeAdjustTarget(direction >= 0.0F ? 1 : 2, step, direction, sink->volume, maxVolume));
  }
}

void PipeWireService::stepMicVolume(float step, float direction, float maxVolume) {
  if (const auto* source = defaultSource(); source != nullptr) {
    setMicVolume(relativeAdjustTarget(direction >= 0.0F ? 3 : 4, step, direction, source->volume, maxVolume));
  }
}
