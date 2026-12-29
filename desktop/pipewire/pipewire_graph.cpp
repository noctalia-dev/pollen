#include "pipewire/pipewire_graph.h"

#include "pipewire/audio_media_class.h"
#include "pipewire/audio_route_selection.h"
#include "pipewire/pipewire_props.h"
#include "pipewire/pipewire_state.h"
#include "pipewire/privacy_capture_classification.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <pipewire/device.h>
#include <pipewire/extensions/metadata.h>
#include <pipewire/keys.h>
#include <pipewire/pipewire.h>
#include <spa/param/props.h>
#include <spa/param/route.h>
#include <spa/pod/iter.h>
#include <spa/pod/parser.h>
#include <spa/utils/dict.h>
#include <utility>

namespace {

  constexpr auto kVolumeWriteGuardDuration = std::chrono::milliseconds(400);
  constexpr auto kSystemSoundsKey = "restore.stream.Output/Audio.media.role:Notification";

  // Registry events.
  void onRegistryGlobal(
      void* data, std::uint32_t id, std::uint32_t, const char* type, std::uint32_t version, const spa_dict* props
  ) {
    static_cast<PipeWireGraph*>(data)->onRegistryGlobal(id, type, version, props);
  }

  void onRegistryGlobalRemove(void* data, std::uint32_t id) {
    static_cast<PipeWireGraph*>(data)->onRegistryGlobalRemove(id);
  }

  const pw_registry_events kRegistryEvents = {
      .version = PW_VERSION_REGISTRY_EVENTS,
      .global = onRegistryGlobal,
      .global_remove = onRegistryGlobalRemove,
  };

  void onClientInfo(void* data, const pw_client_info* info) {
    auto* client = static_cast<PipeWireClientData*>(data);
    client->graph->onClientInfo(client->id, info);
  }

  const pw_client_events kClientEvents = {
      .version = PW_VERSION_CLIENT_EVENTS,
      .info = onClientInfo,
      .permissions = nullptr,
  };

  // Device events
  void onDeviceInfo(void* data, const pw_device_info* info) {
    auto* dev = static_cast<PipeWireDeviceData*>(data);
    dev->graph->onDeviceInfo(dev->id, info);
  }

  void
  onDeviceParam(void* data, int sequence, std::uint32_t id, std::uint32_t index, std::uint32_t, const spa_pod* param) {
    auto* dev = static_cast<PipeWireDeviceData*>(data);
    dev->graph->onDeviceParam(dev->id, sequence, id, index, param);
  }

  const pw_device_events kDeviceEvents = {
      .version = PW_VERSION_DEVICE_EVENTS,
      .info = onDeviceInfo,
      .param = onDeviceParam,
  };

  // Node events.
  void onNodeInfo(void* data, const pw_node_info* info) {
    auto* nd = static_cast<PipeWireNodeData*>(data);
    nd->graph->onNodeInfo(nd->id, info);
  }

  void onNodeParam(void* data, int, std::uint32_t id, std::uint32_t index, std::uint32_t next, const spa_pod* param) {
    auto* nd = static_cast<PipeWireNodeData*>(data);
    nd->graph->onNodeParam(nd->id, id, index, next, param);
  }

  const pw_node_events kNodeEvents = {
      .version = PW_VERSION_NODE_EVENTS,
      .info = onNodeInfo,
      .param = onNodeParam,
  };

  struct MetadataData {
    PipeWireGraph* graph = nullptr;
    struct pw_metadata* proxy = nullptr;
    struct pw_metadata** slot = nullptr;
    spa_hook* listener = nullptr;
  };

  // Default sink/source metadata.
  int onMetadataProperty(void* data, std::uint32_t subject, const char* key, const char*, const char* value) {
    auto* md = static_cast<MetadataData*>(data);
    if (key == nullptr) {
      // PipeWire cleared every key for this subject, including target.object.
      md->graph->onTargetObjectMetadata(subject, {});
      return 0;
    }

    if (std::strcmp(key, "default.audio.sink") == 0 || std::strcmp(key, "default.audio.source") == 0) {
      if (value == nullptr) {
        return 0;
      }
      const std::string name = pipewire_props::defaultMetadataNodeName(std::string_view(value));
      if (!name.empty()) {
        spa_dict_item items[] = {{.key = key, .value = name.c_str()}};
        spa_dict dict{.flags = 0, .n_items = 1, .items = items};
        md->graph->parseDefaultNodes(&dict);
      }
      return 0;
    }

    if (std::strcmp(key, PW_KEY_TARGET_OBJECT) == 0) {
      // value == nullptr means the property was cleared (route reset to default).
      md->graph->onTargetObjectMetadata(subject, value != nullptr ? std::string(value) : std::string{});
      return 0;
    }

    return 0;
  }

  const pw_metadata_events kMetadataEvents = {
      .version = PW_VERSION_METADATA_EVENTS,
      .property = onMetadataProperty,
  };

  // WirePlumber's saved stream volumes.
  int onRouteSettingsProperty(void* data, std::uint32_t, const char* key, const char*, const char* value) {
    // A null key clears every key.
    if (key == nullptr || std::strcmp(key, kSystemSoundsKey) == 0) {
      static_cast<MetadataData*>(data)->graph->onSystemSoundsMetadata(key != nullptr ? value : nullptr);
    }
    return 0;
  }

  const pw_metadata_events kRouteSettingsEvents = {
      .version = PW_VERSION_METADATA_EVENTS,
      .property = onRouteSettingsProperty,
  };

} // namespace

PipeWireGraph::PipeWireGraph(std::function<void()> changed) : m_changed(std::move(changed)) {}

PipeWireGraph::~PipeWireGraph() { detach(); }

bool PipeWireGraph::attach(pw_core* core) {
  m_core = core;
  m_registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
  if (m_registry == nullptr) {
    return false;
  }
  m_registryListener = new spa_hook{};
  spa_zero(*m_registryListener);
  pw_registry_add_listener(m_registry, m_registryListener, &kRegistryEvents, this);
  return true;
}

void PipeWireGraph::detach() {
  m_pendingDefaultAudioDevicePropsEnum = false;

  // Destroy node proxies and their listeners.
  for (auto& [id, nd] : m_nodes) {
    (void)id;
    if (nd->listener != nullptr) {
      spa_hook_remove(nd->listener);
      delete nd->listener;
    }
    if (nd->proxy != nullptr) {
      pw_proxy_destroy(reinterpret_cast<pw_proxy*>(nd->proxy));
    }
  }
  m_nodes.clear();

  for (auto& [id, client] : m_clients) {
    (void)id;
    if (client.listener != nullptr) {
      spa_hook_remove(client.listener);
      delete client.listener;
    }
    if (client.proxy != nullptr) {
      pw_proxy_destroy(reinterpret_cast<pw_proxy*>(client.proxy));
    }
  }
  m_clients.clear();

  for (auto& [id, device] : m_devices) {
    (void)id;
    if (device.listener != nullptr) {
      spa_hook_remove(device.listener);
      delete device.listener;
    }
    if (device.proxy != nullptr) {
      pw_proxy_destroy(reinterpret_cast<pw_proxy*>(device.proxy));
    }
  }
  m_devices.clear();
  m_links.clear();
  m_metadataTargetObjects.clear();

  for (auto& cleanup : m_metadataCleanups) {
    cleanup();
  }
  m_metadataCleanups.clear();
  m_defaultMetadata = nullptr;
  m_routeSettings = nullptr;
  m_systemSoundsVolume.reset();
  m_defaultSinkName.clear();
  m_defaultSourceName.clear();
  if (m_registryListener != nullptr) {
    spa_hook_remove(m_registryListener);
    delete m_registryListener;
    m_registryListener = nullptr;
  }

  if (m_registry != nullptr) {
    pw_proxy_destroy(reinterpret_cast<pw_proxy*>(m_registry));
    m_registry = nullptr;
  }
  m_core = nullptr;
}

bool PipeWireGraph::takePendingDeviceParamsEnum() { return std::exchange(m_pendingDefaultAudioDevicePropsEnum, false); }

bool PipeWireGraph::setApplicationVolumeSinks(const std::vector<std::string>& names) {
  if (names == m_applicationVolumeSinks) {
    return false;
  }
  m_applicationVolumeSinks = names;
  return true;
}

void PipeWireGraph::setDefaultNodeName(bool sink, std::string name) {
  (sink ? m_defaultSinkName : m_defaultSourceName) = std::move(name);
}

void PipeWireGraph::enumDefaultAudioDeviceParams() {
  for (auto& [id, nd] : m_nodes) {
    (void)id;
    if (nd == nullptr || nd->proxy == nullptr) {
      continue;
    }
    if (nd->mediaClass != "Audio/Sink" && nd->mediaClass != "Audio/Source") {
      continue;
    }
    if (nd->hasReadablePropsParam) {
      pw_node_enum_params(nd->proxy, 0, SPA_PARAM_Props, 0, UINT32_MAX, nullptr);
    }
    if (nd->hasReadableRouteParam) {
      pw_node_enum_params(nd->proxy, 0, SPA_PARAM_Route, 0, UINT32_MAX, nullptr);
    }
  }
}

void PipeWireGraph::onRegistryGlobal(std::uint32_t id, const char* type, std::uint32_t, const spa_dict* props) {
  if (std::strcmp(type, PW_TYPE_INTERFACE_Client) == 0) {
    PipeWireClientData client;
    client.graph = this;
    client.id = id;
    pipewire_props::applyClientPropsFromDict(client, props);
    auto [it, inserted] = m_clients.insert_or_assign(id, std::move(client));

    auto& stored = it->second;
    if (inserted) {
      auto* proxy = static_cast<pw_client*>(pw_registry_bind(m_registry, id, type, PW_VERSION_CLIENT, sizeof(void*)));
      if (proxy != nullptr) {
        stored.proxy = proxy;
        stored.listener = new spa_hook{};
        spa_zero(*stored.listener);
        pw_client_add_listener(proxy, stored.listener, &kClientEvents, &stored);
      }
    }

    for (auto& [_, node] : m_nodes) {
      if (node != nullptr) {
        refreshNodeIdentity(*node);
      }
    }
    // New client metadata can improve already-known stream node identity.
    m_changed();
    return;
  }

  if (std::strcmp(type, PW_TYPE_INTERFACE_Device) == 0) {
    PipeWireDeviceData device;
    device.graph = this;
    device.id = id;
    device.card.identify(props);
    auto [it, inserted] = m_devices.insert_or_assign(id, std::move(device));

    auto& stored = it->second;
    if (inserted) {
      auto* proxy = static_cast<pw_device*>(pw_registry_bind(m_registry, id, type, PW_VERSION_DEVICE, sizeof(void*)));
      if (proxy != nullptr) {
        stored.proxy = proxy;
        stored.listener = new spa_hook{};
        spa_zero(*stored.listener);
        pw_device_add_listener(proxy, stored.listener, &kDeviceEvents, &stored);
        std::uint32_t params[] = {SPA_PARAM_Route};
        pw_device_subscribe_params(proxy, params, 1);
      }
    }
    return;
  }

  if (std::strcmp(type, PW_TYPE_INTERFACE_Link) == 0) {
    PipeWireLinkData link;
    link.id = id;
    link.outputNodeId = pipewire_props::parseUint32Or(pipewire_props::dictGet(props, PW_KEY_LINK_OUTPUT_NODE));
    link.inputNodeId = pipewire_props::parseUint32Or(pipewire_props::dictGet(props, PW_KEY_LINK_INPUT_NODE));
    if (link.outputNodeId != 0 && link.inputNodeId != 0) {
      m_links.insert_or_assign(id, link);
      m_changed();
    }
    return;
  }

  // Track audio nodes and privacy-relevant stream nodes.
  if (std::strcmp(type, PW_TYPE_INTERFACE_Node) == 0) {
    std::string mediaClass = pipewire_props::dictGet(props, PW_KEY_MEDIA_CLASS);
    normalizeAudioMediaClass(mediaClass);

    if (!isTrackedNodeClass(mediaClass)) {
      return;
    }

    auto nd = std::make_unique<PipeWireNodeData>();
    nd->graph = this;
    nd->id = id;
    nd->serial = pipewire_props::parseUint64Or(pipewire_props::dictGet(props, PW_KEY_OBJECT_SERIAL));
    nd->name = pipewire_props::dictGet(props, PW_KEY_NODE_NAME);
    nd->description = pipewire_props::dictGet(props, PW_KEY_NODE_DESCRIPTION);
    if (nd->description.empty()) {
      nd->description = pipewire_props::dictGet(props, PW_KEY_NODE_NICK);
    }
    if (nd->description.empty()) {
      nd->description = nd->name;
    }
    nd->clientId = pipewire_props::parseUint32Or(pipewire_props::dictGet(props, "client.id"));
    nd->deviceId = pipewire_props::parseUint32Or(pipewire_props::dictGet(props, "device.id"));
    nd->profileDevice = pipewire_props::parseInt32Or(pipewire_props::dictGet(props, "card.profile.device"));
    nd->applicationName = pipewire_props::dictGet(props, "application.name");
    if (nd->applicationName.empty()) {
      nd->applicationName = pipewire_props::dictGet(props, "client.name");
    }
    nd->applicationId = pipewire_props::dictGet(props, "application.id");
    if (nd->applicationId.ends_with(".desktop")) {
      nd->applicationId.erase(nd->applicationId.size() - std::string_view(".desktop").size());
    }
    nd->applicationBinary = pipewire_props::dictGet(props, "application.process.binary");
    if (nd->applicationName.empty()) {
      nd->applicationName = nd->applicationBinary;
    }
    if (nd->applicationName.empty()) {
      nd->applicationName = nd->description;
    }

    nd->streamTitle = pipewire_props::dictGet(props, "media.title");
    nd->mediaName = pipewire_props::dictGet(props, "media.name");
    if (nd->streamTitle.empty()) {
      nd->streamTitle = nd->mediaName;
    }
    if (nd->streamTitle.empty()) {
      nd->streamTitle = pipewire_props::dictGet(props, "node.nick");
    }
    if (nd->streamTitle.empty()) {
      nd->streamTitle = pipewire_props::dictGet(props, PW_KEY_NODE_DESCRIPTION);
    }

    nd->iconName = pipewire_props::dictGet(props, "application.icon-name");
    if (nd->iconName.empty()) {
      nd->iconName = pipewire_props::dictGet(props, "node.icon-name");
    }
    if (nd->iconName.empty()) {
      nd->iconName = nd->applicationBinary;
    }
    nd->mediaClass = mediaClass;
    pipewire_props::applyStreamFilterPropsFromDict(*nd, props, false);
    const bool audioDeviceNode = mediaClass == "Audio/Sink" || mediaClass == "Audio/Source";
    applyVolumePropsFromDict(*nd, props, !audioDeviceNode);
    refreshNodeIdentity(*nd);

    // Bind to the node to receive param updates
    auto* proxy = static_cast<pw_node*>(pw_registry_bind(m_registry, id, type, PW_VERSION_NODE, sizeof(void*)));
    if (proxy != nullptr) {
      nd->proxy = proxy;
      nd->listener = new spa_hook{};
      spa_zero(*nd->listener);
      pw_node_add_listener(proxy, nd->listener, &kNodeEvents, nd.get());

      // Subscribe to Props param changes
      std::uint32_t params[] = {SPA_PARAM_Props, SPA_PARAM_Route};
      pw_node_subscribe_params(proxy, params, 2);
    }

    m_nodes[id] = std::move(nd);
    PipeWireNodeData& stored = *m_nodes[id];
    if (stored.mediaClass == "Audio/Sink" || stored.mediaClass == "Audio/Source") {
      m_pendingDefaultAudioDevicePropsEnum = true;
      m_changed();
    } else if (stored.mediaClass != "Stream/Output/Audio") {
      m_changed();
    }
    // Stream/Output/Audio nodes wait for pw_node_info before appearing in Application Volumes.
  }

  if (std::strcmp(type, PW_TYPE_INTERFACE_Metadata) == 0) {
    std::string name = pipewire_props::dictGet(props, PW_KEY_METADATA_NAME);
    if (name == "default") {
      bindMetadata(id, type, kMetadataEvents, m_defaultMetadata);
    } else if (name == "route-settings") {
      bindMetadata(id, type, kRouteSettingsEvents, m_routeSettings);
      if (m_routeSettings != nullptr) {
        m_routeSettingsId = id;
        // The key is absent until a volume has been saved.
        onSystemSoundsMetadata(nullptr);
      }
    }
  }
}

void PipeWireGraph::bindMetadata(
    std::uint32_t id, const char* type, const pw_metadata_events& events, pw_metadata*& slot
) {
  auto* proxy = static_cast<pw_metadata*>(pw_registry_bind(m_registry, id, type, PW_VERSION_METADATA, sizeof(void*)));
  if (proxy == nullptr) {
    return;
  }
  slot = proxy;
  auto* md = new MetadataData{this, proxy, &slot, new spa_hook{}};
  spa_zero(*md->listener);
  pw_metadata_add_listener(proxy, md->listener, &events, md);
  pw_core_sync(m_core, PW_ID_CORE, 0);
  m_metadataCleanups.emplace_back([md] {
    spa_hook_remove(md->listener);
    delete md->listener;
    pw_proxy_destroy(reinterpret_cast<pw_proxy*>(md->proxy));
    if (*md->slot == md->proxy) {
      *md->slot = nullptr;
    }
    delete md;
  });
}

void PipeWireGraph::onSystemSoundsMetadata(const char* value) {
  m_systemSoundsVolume = pipewire_props::savedStreamVolume(value);
}

bool PipeWireGraph::setSystemSoundsVolume(float volume) {
  if (m_routeSettings == nullptr) {
    return false;
  }
  const auto value = pipewire_props::savedStreamVolumeJson(volume);
  if (pw_metadata_set_property(m_routeSettings, PW_ID_CORE, kSystemSoundsKey, "Spa:String:JSON", value.c_str()) < 0) {
    return false;
  }
  m_systemSoundsVolume = volume;
  return true;
}

void PipeWireGraph::onRegistryGlobalRemove(std::uint32_t id) {
  if (m_routeSettings != nullptr && id == m_routeSettingsId) {
    m_routeSettings = nullptr;
    m_systemSoundsVolume.reset();
    return;
  }
  if (auto it = m_clients.find(id); it != m_clients.end()) {
    if (it->second.listener != nullptr) {
      spa_hook_remove(it->second.listener);
      delete it->second.listener;
    }
    if (it->second.proxy != nullptr) {
      pw_proxy_destroy(reinterpret_cast<pw_proxy*>(it->second.proxy));
    }
    m_clients.erase(it);
    for (auto& [_, node] : m_nodes) {
      if (node != nullptr) {
        refreshNodeIdentity(*node);
      }
    }
    m_changed();
    return;
  }

  if (auto it = m_devices.find(id); it != m_devices.end()) {
    if (it->second.listener != nullptr) {
      spa_hook_remove(it->second.listener);
      delete it->second.listener;
    }
    if (it->second.proxy != nullptr) {
      pw_proxy_destroy(reinterpret_cast<pw_proxy*>(it->second.proxy));
    }
    m_devices.erase(it);
    for (auto& [nid, node] : m_nodes) {
      if (node != nullptr && node->deviceId == id) {
        recomputeEffectiveMute(*node);
      }
    }
    m_changed();
    return;
  }

  if (auto it = m_links.find(id); it != m_links.end()) {
    m_links.erase(it);
    m_changed();
    return;
  }

  auto it = m_nodes.find(id);
  if (it == m_nodes.end()) {
    return;
  }

  auto& nd = it->second;
  if (nd->listener != nullptr) {
    spa_hook_remove(nd->listener);
    delete nd->listener;
  }
  if (nd->proxy != nullptr) {
    pw_proxy_destroy(reinterpret_cast<pw_proxy*>(nd->proxy));
  }
  m_nodes.erase(it);
  // Node ids are recycled, so a route left in the metadata must not carry over to the next node.
  m_metadataTargetObjects.erase(id);
  m_changed();
}

void PipeWireGraph::onNodeInfo(std::uint32_t id, const pw_node_info* info) {
  const auto it = m_nodes.find(id);
  if (info == nullptr || it == m_nodes.end()) {
    return;
  }

  auto& nd = *it->second;
  if ((info->change_mask & PW_NODE_CHANGE_MASK_STATE) != 0) {
    nd.running = info->state == PW_NODE_STATE_RUNNING;
  }

  const bool wasProgramStream = pipewire_state::isProgramStreamClass(nd.mediaClass);
  const bool wasPrivacyCandidate = pollen::desktop::pipewire::isPrivacyCandidateClass(nd.mediaClass);
  bool filterPropsChanged = false;
  bool groupingKeyChanged = false;
  bool profileDeviceChanged = false;

  if (info->props != nullptr) {
    std::string mediaClass = pipewire_props::dictGet(info->props, PW_KEY_MEDIA_CLASS);
    if (!mediaClass.empty()) {
      normalizeAudioMediaClass(mediaClass);
      nd.mediaClass = std::move(mediaClass);
    }
    std::string desc = pipewire_props::dictGet(info->props, PW_KEY_NODE_DESCRIPTION);
    if (!desc.empty()) {
      nd.description = desc;
    }
    std::string name = pipewire_props::dictGet(info->props, PW_KEY_NODE_NAME);
    if (!name.empty()) {
      groupingKeyChanged = nd.mediaClass == "Audio/Sink" && nd.name != name;
      nd.name = name;
    }
    std::string appName = pipewire_props::dictGet(info->props, "application.name");
    if (appName.empty()) {
      appName = pipewire_props::dictGet(info->props, "client.name");
    }
    if (!appName.empty()) {
      nd.applicationName = appName;
    }
    std::string appId = pipewire_props::dictGet(info->props, "application.id");
    if (appId.ends_with(".desktop")) {
      appId.erase(appId.size() - std::string_view(".desktop").size());
    }
    if (!appId.empty()) {
      nd.applicationId = appId;
    }
    const std::uint32_t clientId =
        pipewire_props::parseUint32Or(pipewire_props::dictGet(info->props, "client.id"), nd.clientId);
    if (clientId != 0 && clientId != nd.clientId) {
      groupingKeyChanged = groupingKeyChanged || wasProgramStream;
      nd.clientId = clientId;
    }
    const std::uint32_t deviceId =
        pipewire_props::parseUint32Or(pipewire_props::dictGet(info->props, "device.id"), nd.deviceId);
    if (deviceId != 0) {
      nd.deviceId = deviceId;
    }
    // card.profile.device is absent from the registry-global props and only arrives here, after the
    // card already published its routes. It selects which card route drives this node, so a change
    // must re-derive the cached effective mute.
    const std::int32_t profileDevice =
        pipewire_props::parseInt32Or(pipewire_props::dictGet(info->props, "card.profile.device"), nd.profileDevice);
    profileDeviceChanged = profileDevice != nd.profileDevice;
    nd.profileDevice = profileDevice;
    std::string appBinary = pipewire_props::dictGet(info->props, "application.process.binary");
    if (!appBinary.empty()) {
      nd.applicationBinary = appBinary;
      if (nd.applicationName.empty()) {
        nd.applicationName = appBinary;
      }
    }
    std::string mediaName = pipewire_props::dictGet(info->props, "media.title");
    std::string rawMediaName = pipewire_props::dictGet(info->props, "media.name");
    if (!rawMediaName.empty()) {
      nd.mediaName = rawMediaName;
    }
    if (mediaName.empty()) {
      mediaName = rawMediaName;
    }
    if (!mediaName.empty()) {
      nd.streamTitle = mediaName;
    }
    std::string iconName = pipewire_props::dictGet(info->props, "application.icon-name");
    if (iconName.empty()) {
      iconName = pipewire_props::dictGet(info->props, "node.icon-name");
    }
    if (!iconName.empty()) {
      nd.iconName = iconName;
    }
    filterPropsChanged = pipewire_props::applyStreamFilterPropsFromDict(nd, info->props, true);
    const bool audioDevice = nd.mediaClass == "Audio/Sink" || nd.mediaClass == "Audio/Source";
    applyVolumePropsFromDict(nd, info->props, !audioDevice);
    refreshNodeIdentity(nd);
  }

  const bool isStream = pipewire_state::isProgramStreamClass(nd.mediaClass);
  const bool isPrivacyCandidate = pollen::desktop::pipewire::isPrivacyCandidateClass(nd.mediaClass);
  const bool wasStreamReady = nd.streamClassificationReady;
  if (isStream) {
    nd.streamClassificationReady = true;
  }
  if (profileDeviceChanged) {
    recomputeEffectiveMute(nd);
  }
  if (profileDeviceChanged
      || (isStream && (!wasStreamReady || filterPropsChanged))
      || (!m_applicationVolumeSinks.empty()
          && (groupingKeyChanged || (nd.mediaClass == "Audio/Sink" && filterPropsChanged)))
      || wasProgramStream != isStream
      || wasPrivacyCandidate
      || isPrivacyCandidate) {
    m_changed();
  }

  // Refresh readable parameters when their info changes.
  if ((info->change_mask & PW_NODE_CHANGE_MASK_PARAMS) != 0) {
    // Route parameters enumerate the current assignments, including port switches and removals.
    if (!nd.routes.empty()) {
      nd.routes.clear();
      recomputeEffectiveMute(nd);
      m_changed();
    }
    nd.hasReadablePropsParam = false;
    nd.hasReadableRouteParam = false;
    for (std::uint32_t i = 0; i < info->n_params; ++i) {
      const bool readable = (info->params[i].flags & SPA_PARAM_INFO_READ) != 0;
      if (info->params[i].id == SPA_PARAM_Props && readable) {
        nd.hasReadablePropsParam = true;
        pw_node_enum_params(it->second->proxy, 0, SPA_PARAM_Props, 0, UINT32_MAX, nullptr);
      } else if (info->params[i].id == SPA_PARAM_Route && readable) {
        nd.hasReadableRouteParam = true;
        pw_node_enum_params(it->second->proxy, 0, SPA_PARAM_Route, 0, UINT32_MAX, nullptr);
      }
    }
  }
}

void PipeWireGraph::onNodeParam(
    std::uint32_t id, std::uint32_t paramId, std::uint32_t, std::uint32_t, const spa_pod* param
) {
  if ((paramId != SPA_PARAM_Props && paramId != SPA_PARAM_Route) || param == nullptr) {
    return;
  }

  auto it = m_nodes.find(id);
  if (it == m_nodes.end()) {
    return;
  }

  auto& nd = *it->second;
  // Device nodes get their volume/mute authoritatively from mixer-api (onMixerVolumeChanged); their
  // SPA_PARAM_Props volume/mute echoes are ignored. Route availability and mute are still tracked
  // for device selection and effective mute.
  const bool isDeviceNode = nd.mediaClass == "Audio/Sink" || nd.mediaClass == "Audio/Source";
  if (paramId == SPA_PARAM_Route) {
    if (auto parsed = pipewire_props::parseRouteParam(param, nd.routeDirection); parsed.has_value()) {
      auto& route = parsed->route;
      route.index = std::max(route.index, -1);
      const std::uint32_t routeAvailable = route.available;
      const std::uint32_t routeDirection = route.direction;
      const spa_pod* routeProps = parsed->props;
      pipewire_props::upsertRoute(nd.routes, route);

      if (!isDeviceNode
          && routeAvailable != SPA_PARAM_AVAILABILITY_no
          && routeProps != nullptr
          && pipewire_props::routeVolumeDirectionMatchesNode(nd.mediaClass, routeDirection)) {
        pipewire_props::ParsedPropsVolumes fromRoute{};
        pipewire_props::parsePropsObjectVolumeFields(routeProps, pipewire_props::volumeBasis(nd), &fromRoute);
        pipewire_props::mergeIncomingVolumes(nd, fromRoute);
      }
      recomputeEffectiveMute(nd);
      m_changed();
    }
    return;
  }

  // Props volume/mute is authoritative only for program streams; device nodes use mixer-api. Route-less
  // virtual sources still report their monitor-port mute here, which mixer-api does not track.
  if (isDeviceNode) {
    if (nd.mediaClass == "Audio/Sink" && pipewire_props::applySpeakerMap(nd, param)) {
      m_changed();
    }
    if (nd.mediaClass == "Audio/Source" && !nd.hasRoute) {
      if (const spa_pod_prop* prop = spa_pod_find_prop(param, nullptr, SPA_PROP_monitorMute); prop != nullptr) {
        bool monitorMuted = false;
        if (spa_pod_get_bool(&prop->value, &monitorMuted) == 0 && monitorMuted != nd.monitorMute) {
          nd.monitorMute = monitorMuted;
          recomputeEffectiveMute(nd);
          m_changed();
        }
      }
    }
    return;
  }

  pipewire_props::ParsedPropsVolumes parsed{};
  pipewire_props::parsePropsObjectVolumeFields(param, pipewire_props::volumeBasis(nd), &parsed);

  const auto* obj = reinterpret_cast<const spa_pod_object*>(param);
  const spa_pod_prop* prop = nullptr;
  SPA_POD_OBJECT_FOREACH(obj, prop) {
    if (prop->key == SPA_PROP_mute) {
      bool swMuted = false;
      if (spa_pod_get_bool(&prop->value, &swMuted) == 0) {
        nd.swMute = swMuted;
      }
    }
  }

  float candidateVol = pipewire_props::resolvedVolume(parsed);
  if (candidateVol >= 0.0F) {
    pipewire_props::mergeIncomingVolumes(nd, parsed);
  }

  recomputeEffectiveMute(nd);

  m_changed();
}

void PipeWireGraph::onClientInfo(std::uint32_t id, const pw_client_info* info) {
  if (info == nullptr || info->props == nullptr) {
    return;
  }

  auto it = m_clients.find(id);
  if (it == m_clients.end()) {
    return;
  }

  if (!pipewire_props::applyClientPropsFromDict(it->second, info->props)) {
    return;
  }

  for (auto& [_, node] : m_nodes) {
    if (node != nullptr) {
      refreshNodeIdentity(*node);
    }
  }
  m_changed();
}

void PipeWireGraph::finishCardQueries(int sequence) {
  for (auto& [id, device] : m_devices) {
    if (device.cardSync == sequence) {
      device.card.publish();
      device.cardSync = -1;
    }
  }
}

void PipeWireGraph::onDeviceInfo(std::uint32_t id, const pw_device_info* info) {
  if (info == nullptr) {
    return;
  }
  auto it = m_devices.find(id);
  if (it == m_devices.end() || it->second.proxy == nullptr) {
    return;
  }

  if (it->second.card.refresh(it->second.proxy, *info)) {
    it->second.cardSync = pw_core_sync(m_core, PW_ID_CORE, 0);
    if (it->second.cardSync < 0) {
      // The remote is no longer usable. Discard its choices until reconnect.
      it->second.card = {};
    }
  }
  if ((info->change_mask & PW_DEVICE_CHANGE_MASK_PARAMS) != 0) {
    // A Route refresh replaces the active assignments; physical port indices can change.
    if (!it->second.routes.empty()) {
      it->second.routes.clear();
      for (auto& [nid, node] : m_nodes) {
        if (node != nullptr && node->deviceId == id) {
          recomputeEffectiveMute(*node);
        }
      }
      m_changed();
    }
    for (std::uint32_t i = 0; i < info->n_params; ++i) {
      if (info->params[i].id == SPA_PARAM_Route && (info->params[i].flags & SPA_PARAM_INFO_READ) != 0) {
        pw_device_enum_params(it->second.proxy, 0, SPA_PARAM_Route, 0, UINT32_MAX, nullptr);
      }
    }
  }
}

void PipeWireGraph::onDeviceParam(
    std::uint32_t id, int sequence, std::uint32_t paramId, std::uint32_t index, const spa_pod* param
) {
  if (param == nullptr) {
    return;
  }

  auto it = m_devices.find(id);
  if (it == m_devices.end()) {
    return;
  }

  if (paramId != SPA_PARAM_Route) {
    it->second.card.update(sequence, paramId, param);
    return;
  }
  auto parsed = pipewire_props::parseRouteParam(param, 0);
  if (!parsed.has_value()) {
    return;
  }
  if (parsed->route.index < 0) {
    parsed->route.index = static_cast<std::int32_t>(index);
  }
  pipewire_props::upsertRoute(it->second.routes, parsed->route);

  // Device volume is authoritative through mixer-api; only route mute feeds effective mute here.
  for (auto& [nid, node] : m_nodes) {
    if (node != nullptr && node->deviceId == id) {
      recomputeEffectiveMute(*node);
    }
  }
  m_changed();
}

void PipeWireGraph::parseDefaultNodes(const spa_dict* props) {
  std::string sinkName = pipewire_props::dictGet(props, "default.audio.sink");
  std::string sourceName = pipewire_props::dictGet(props, "default.audio.source");

  bool changed = false;
  if (!sinkName.empty() && sinkName != m_defaultSinkName) {
    m_defaultSinkName = sinkName;
    changed = true;
  }
  if (!sourceName.empty() && sourceName != m_defaultSourceName) {
    m_defaultSourceName = sourceName;
    changed = true;
  }

  if (changed) {
    m_pendingDefaultAudioDevicePropsEnum = true;
    m_changed();
  }
}

void PipeWireGraph::onMixerVolumeChanged(std::uint32_t id, const MixerLevels& levels) {
  const auto it = m_nodes.find(id);
  if (it == m_nodes.end()) {
    return;
  }
  auto& nd = *it->second;
  if (nd.mediaClass != "Audio/Sink" && nd.mediaClass != "Audio/Source") {
    return;
  }

  const bool changed = pipewire_props::applyMixerLevels(nd, levels);
  const bool before = nd.muted;
  recomputeEffectiveMute(nd);
  if (changed || before != nd.muted) {
    m_changed();
  }
}

void PipeWireGraph::onTargetObjectMetadata(std::uint32_t subject, const std::string& target) {
  if (target.empty() && subject == PW_ID_ANY) {
    if (m_metadataTargetObjects.empty()) {
      return;
    }
    m_metadataTargetObjects.clear();
  } else if (target.empty()) {
    if (m_metadataTargetObjects.erase(subject) == 0) {
      return;
    }
  } else {
    const auto it = m_metadataTargetObjects.find(subject);
    if (it != m_metadataTargetObjects.end() && it->second == target) {
      return;
    }
    m_metadataTargetObjects.insert_or_assign(subject, target);
  }
  m_changed();
}

void PipeWireGraph::refreshNodeIdentity(PipeWireNodeData& nd) {
  const auto it = m_clients.find(nd.clientId);
  if (it == m_clients.end()) {
    return;
  }
  const PipeWireClientData& client = it->second;
  if ((nd.applicationName.empty()
       || nd.applicationName == "audio-src"
       || nd.applicationName == "audio-sink"
       || nd.applicationName == "audio-source")
      && !client.name.empty()) {
    nd.applicationName = client.name;
  }
  if ((nd.applicationId.empty() || nd.applicationId == "audio-src") && !client.appId.empty()) {
    nd.applicationId = client.appId;
  }
  if ((nd.applicationBinary.empty() || nd.applicationBinary == "audio-src") && !client.binary.empty()) {
    nd.applicationBinary = client.binary;
  }
  if (nd.iconName.empty() && !client.iconName.empty()) {
    nd.iconName = client.iconName;
  }

  // QEMU sets target.object (the libvirt VM name) but never application.name. Surface that name as
  // the identity. Runs unconditionally, not gated on applicationName: onClientInfo fires before
  // target.object is populated and would otherwise pin applicationName to "QEMU" for the stream's
  // lifetime; onNodeInfo fills target.object in later.
  if (pipewire_state::isQemuStreamNode(nd)) {
    const auto& target = nd.requestedTarget();
    const std::string renameTo = target.empty() ? std::string{"QEMU"} : target;
    nd.applicationName = renameTo;
    // Slugify the free-form VM name into a lowercase-hyphenated reverse-DNS suffix.
    std::string idSuffix;
    idSuffix.reserve(renameTo.size());
    bool prevDash = false;
    for (const char ch : renameTo) {
      const auto u = static_cast<unsigned char>(ch);
      const bool alphanumeric = (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || (u >= '0' && u <= '9');
      if (alphanumeric) {
        idSuffix.push_back(static_cast<char>(std::tolower(u)));
        prevDash = false;
      } else if (!prevDash) {
        idSuffix.push_back('-');
        prevDash = true;
      }
    }
    while (!idSuffix.empty() && idSuffix.back() == '-') {
      idSuffix.pop_back();
    }
    if (idSuffix.empty()) {
      idSuffix = "qemu";
    }
    nd.applicationId = "org.qemu.vm." + idSuffix;
  }
}

void PipeWireGraph::recomputeEffectiveMute(PipeWireNodeData& nd) {
  const std::uint32_t wantDir = pipewire_props::routeDirectionForMediaClass(nd.mediaClass);
  // SPA_DIRECTION_INPUT == 0, so guard on the media class rather than `wantDir != 0` (which would skip sources).
  const bool isDeviceNode = nd.mediaClass == "Audio/Sink" || nd.mediaClass == "Audio/Source";
  const PipeWireDeviceRoute* nodeRoute =
      isDeviceNode ? activeAudioDeviceRoute(nd.routes, wantDir, kAnyProfileDevice) : nullptr;
  const PipeWireDeviceRoute* deviceRoute = nullptr;
  if (nd.deviceId != 0 && isDeviceNode) {
    const auto it = m_devices.find(nd.deviceId);
    if (it != m_devices.end()) {
      deviceRoute = activeAudioDeviceRoute(it->second.routes, wantDir, nd.profileDevice);
    }
  }

  bool routeMuted = false;
  if (nodeRoute != nullptr) {
    nd.hasRoute = true;
    nd.routeIndex = nodeRoute->index;
    nd.routeDevice = nodeRoute->device;
    nd.routeDirection = nodeRoute->direction;
    nd.nodeRouteMute = nodeRoute->muted;
    routeMuted = nodeRoute->muted;
  } else {
    nd.hasRoute = false;
    nd.routeIndex = -1;
    nd.routeDevice = -1;
    nd.nodeRouteMute = false;
  }

  const bool deviceRouteMuted = deviceRoute != nullptr && deviceRoute->muted;
  const bool monitorMuted = nd.mediaClass == "Audio/Source" && nodeRoute == nullptr && nd.monitorMute;
  nd.muted = nd.swMute || routeMuted || deviceRouteMuted || monitorMuted;
}

void PipeWireGraph::applyVolumePropsFromDict(
    PipeWireNodeData& nd, const spa_dict* props, bool applyMixerFieldsFromDict
) {
  if (props == nullptr) {
    return;
  }

  if (applyMixerFieldsFromDict) {
    float candidate = -1.0F;
    if (const auto maybeChannelmixVolume =
            pipewire_props::parseFloat(pipewire_props::dictGet(props, "channelmix.volume"));
        maybeChannelmixVolume.has_value()) {
      candidate = std::clamp(*maybeChannelmixVolume, 0.0F, 1.5F);
    } else if (
        const auto maybeVolume = pipewire_props::parseFloat(pipewire_props::dictGet(props, "volume"));
        maybeVolume.has_value()
    ) {
      candidate = std::clamp(*maybeVolume, 0.0F, 1.5F);
    }

    if (candidate >= 0.0F && !pipewire_props::shouldRejectVolumeWrite(nd, candidate)) {
      nd.volume = candidate;
      pipewire_props::confirmVolumeWrite(nd, candidate);
    }

    if (const auto maybeChannelmixMuted = pipewire_props::parseBool(pipewire_props::dictGet(props, "channelmix.mute"));
        maybeChannelmixMuted.has_value()) {
      nd.swMute = *maybeChannelmixMuted;
    } else if (
        const auto maybeMuted = pipewire_props::parseBool(pipewire_props::dictGet(props, "mute"));
        maybeMuted.has_value()
    ) {
      nd.swMute = *maybeMuted;
    }
  }

  recomputeEffectiveMute(nd);
}

void PipeWireGraph::noteVolumeWritten(PipeWireNodeData& nd, float volume) {
  nd.lastWrittenVolume = volume;
  nd.volumeWriteGuardUntil = std::chrono::steady_clock::now() + kVolumeWriteGuardDuration;
}
