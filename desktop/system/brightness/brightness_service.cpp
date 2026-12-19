#include "system/brightness/brightness_service.h"

#include "config/config_types.h"
#include "core/inotify/inotify.h"
#include "core/log.h"
#include "dbus/system_bus.h"
#include "ipc/ipc_arg_parse.h"
#include "ipc/ipc_service.h"
#include "system/brightness/backlight_sysfs.h"
#include "system/brightness/brightness_scheduler.h"
#include "system/brightness/ddc_client.h"
#include "system/brightness/ddc_worker.h"
#include "system/day_night_schedule.h"
#include "system/process/process.h"
#include "umbriel/compositor_platform.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <queue>
#include <sdbus-c++/IProxy.h>
#include <sdbus-c++/Types.h>
#include <set>
#include <string>
#include <string_view>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog("brightness");
  constexpr float kDefaultBrightnessStep = 0.05F;

  namespace fs = std::filesystem;

  namespace ddc = brightness::ddc;
  namespace sysfs = brightness::sysfs;
  constexpr std::chrono::seconds kDdcFailureCooldown{30};
  constexpr int kDdcFailureThreshold = 3;
  enum class RuntimeBackend : std::uint8_t {
    Backlight,
    Ddcutil,
  };

  struct DisplayInternal {
    BrightnessDisplay pub;
    RuntimeBackend backend = RuntimeBackend::Backlight;
    int maxRaw = 0;
    std::string backlightName;
    std::string sysfsPath;
    std::string connectorName;
    int inotifyWd = -1;

    int ddcBus = -1;
    // Incremented on each user brightness write; completions with an older epoch are ignored.
    std::uint64_t ddcWriteEpoch = 0;
    int failureCount = 0;
    bool quarantined = false;
    std::chrono::steady_clock::time_point cooldownUntil;
  };

  const sdbus::ServiceName kLogindBusName{"org.freedesktop.login1"};
  constexpr auto kLogindManagerInterface = "org.freedesktop.login1.Manager";
  constexpr auto kLogindSessionInterface = "org.freedesktop.login1.Session";

  std::string joinBrightnessDisplayIds(const BrightnessService& service) {
    std::string out;
    for (const auto& display : service.displays()) {
      if (!display.controllable) {
        continue;
      }
      if (!out.empty()) {
        out += ", ";
      }
      out += display.id;
    }
    return out;
  }

  const WaylandOutput* findOutputByConnector(const WaylandConnection& wayland, std::string_view connectorName) {
    if (connectorName.empty()) {
      return nullptr;
    }
    for (const auto& output : wayland.outputs()) {
      if (output.connectorName == connectorName) {
        return &output;
      }
    }
    return nullptr;
  }

  BrightnessBackendPreference backendPreferenceForOutput(const BrightnessConfig& config, const WaylandOutput* output) {
    if (output == nullptr) {
      return BrightnessBackendPreference::Auto;
    }

    for (const auto& override : config.monitorOverrides) {
      const std::string match = !override.match.empty() ? override.match : std::string{};
      if (match.empty() || !outputMatchesSelector(match, *output)) {
        continue;
      }
      if (override.backend.has_value()) {
        return *override.backend;
      }
      break;
    }

    return BrightnessBackendPreference::Auto;
  }

  // Returns the explicit backlight device name/path configured for this output, if any.
  std::optional<std::string> backlightDeviceForOutput(const BrightnessConfig& config, const WaylandOutput* output) {
    if (output == nullptr) {
      return std::nullopt;
    }

    for (const auto& override : config.monitorOverrides) {
      if (override.match.empty() || !outputMatchesSelector(override.match, *output)) {
        continue;
      }
      if (override.backlightDevice.has_value()) {
        return override.backlightDevice;
      }
      break;
    }

    return std::nullopt;
  }

  void applyOutputMetadata(BrightnessDisplay& display, const WaylandOutput& output) {
    display.label = output.description.empty() ? output.connectorName : output.description;
    display.physicalWidth = output.width;
    display.physicalHeight = output.height;
    display.logicalWidth = output.logicalWidth;
    display.logicalHeight = output.logicalHeight;
    display.scaleNumerator = output.configuredScaleNumerator;
  }

  BrightnessDisplay disabledDisplayForOutput(const WaylandOutput& output) {
    BrightnessDisplay display;
    display.id = output.connectorName;
    display.controllable = false;
    applyOutputMetadata(display, output);
    if (display.label.empty()) {
      display.label = output.connectorName;
    }
    return display;
  }

  struct BacklightCandidate {
    DisplayInternal display;
    bool exactDrmMatch = false;
    std::string type;
  };

  sdbus::ObjectPath resolveSessionPath(sdbus::IConnection& connection) {
    try {
      auto managerProxy = sdbus::createProxy(connection, kLogindBusName, sdbus::ObjectPath{"/org/freedesktop/login1"});

      if (const char* sessionId = std::getenv("XDG_SESSION_ID"); sessionId != nullptr && sessionId[0] != '\0') {
        try {
          sdbus::ObjectPath sessionPath;
          managerProxy->callMethod("GetSession")
              .onInterface(kLogindManagerInterface)
              .withArguments(std::string(sessionId))
              .storeResultsTo(sessionPath);
          return sessionPath;
        } catch (const sdbus::Error& e) {
          kLog.debug("failed to resolve logind session via XDG_SESSION_ID={}: {}", sessionId, e.what());
        }
      }

      sdbus::ObjectPath sessionPath;
      managerProxy->callMethod("GetSessionByPID")
          .onInterface(kLogindManagerInterface)
          .withArguments(static_cast<std::uint32_t>(::getpid()))
          .storeResultsTo(sessionPath);
      return sessionPath;
    } catch (const sdbus::Error& e) {
      kLog.warn("failed to resolve logind session: {}", e.what());
      return sdbus::ObjectPath{"/org/freedesktop/login1/session/auto"};
    }
  }

  std::map<int, std::string> pinnedConnectorByBus(const BrightnessConfig& config, const WaylandConnection& wayland) {
    std::map<int, std::string> pins;
    std::set<int> contestedBuses;

    for (const auto& output : wayland.outputs()) {
      if (output.connectorName.empty()) {
        continue;
      }

      const auto override = std::ranges::find_if(config.monitorOverrides, [&output](const auto& entry) {
        return !entry.match.empty() && outputMatchesSelector(entry.match, output);
      });
      if (override == config.monitorOverrides.end() || !override->ddcBus.has_value()) {
        continue;
      }

      const BrightnessBackendPreference preference = backendPreferenceForOutput(config, &output);
      if (preference == BrightnessBackendPreference::None || preference == BrightnessBackendPreference::Backlight) {
        kLog.debug(
            "ignoring ddc_bus {} for connector '{}' because backend is not set to 'ddcutil'", *override->ddcBus,
            output.connectorName
        );
        continue;
      }

      if (const auto [it, inserted] = pins.try_emplace(*override->ddcBus, output.connectorName); !inserted) {
        kLog.warn(
            "ignoring ddc_bus {} because both '{}' and '{}' pin it; only one connector can own a bus",
            *override->ddcBus, it->second, output.connectorName
        );
        contestedBuses.insert(*override->ddcBus);
      }
    }

    for (const int contestedBus : contestedBuses) {
      pins.erase(contestedBus);
    }

    return pins;
  }

} // namespace

struct BrightnessService::Impl {
  SystemBus* bus = nullptr;
  WaylandConnection& wayland;
  CompositorPlatform& platform;
  BrightnessConfig activeConfig;
  LocationConfig locationConfig;
  ChangeCallback changeCallback;

  std::vector<BrightnessDisplay> publicDisplays;
  std::vector<DisplayInternal> internals;

  std::optional<double> resolvedLatitude;
  std::optional<double> resolvedLongitude;
  brightness::BrightnessScheduler scheduler;

  std::unique_ptr<sdbus::IProxy> sessionProxy;
  sdbus::ObjectPath sessionPath;

  Inotify m_inotify;

  int epollFd = -1;
  std::uint64_t generation = 0;
  std::uint64_t discoveryEpoch = 0;
  BrightnessDdcRetryDelays retryDelays;
  std::size_t discoveryRetryCount = 0;
  bool discoveryExhausted = false;
  bool warnedMissingDdcutil = false;

  brightness::DdcWorker ddcWorker;

  Impl(
      SystemBus* systemBus, CompositorPlatform& compositorPlatform, BrightnessConfig config, LocationConfig location,
      BrightnessDdcRetryDelays ddcRetryDelays, BrightnessScheduleTiming scheduleTiming, BrightnessClockFn clockFn
  )
      : bus(systemBus), wayland(compositorPlatform.wayland()), platform(compositorPlatform),
        activeConfig(std::move(config)), locationConfig(std::move(location)),
        scheduler(scheduleTiming, std::move(clockFn)), retryDelays(ddcRetryDelays) {
    setupPollFds();
  }

  ~Impl() {
    ddcWorker.stop();
    clearBacklightWatches();
    if (epollFd >= 0) {
      ::close(epollFd);
    }
  }

  void setupPollFds() {
    if (epollFd < 0 && (m_inotify.fd() >= 0 || ddcWorker.fd() >= 0)) {
      epollFd = epoll_create1(EPOLL_CLOEXEC);
      if (epollFd < 0) {
        kLog.warn("epoll_create1 failed, brightness watcher integration degraded");
        return;
      }

      auto addFd = [this](int fd) {
        if (fd < 0) {
          return;
        }
        epoll_event event{};
        event.events = EPOLLIN;
        event.data.fd = fd;
        if (epoll_ctl(epollFd, EPOLL_CTL_ADD, fd, &event) != 0) {
          kLog.warn("epoll_ctl add failed for fd {}", fd);
        }
      };

      addFd(m_inotify.fd());
      addFd(ddcWorker.fd());
    }
  }

  std::vector<brightness::ScheduledDisplay> buildScheduledDisplays() const {
    std::vector<brightness::ScheduledDisplay> out;
    out.reserve(internals.size());
    for (const auto& display : internals) {
      brightness::ScheduledDisplay entry;
      entry.id = display.pub.id;
      entry.connectorName = display.connectorName;
      entry.brightness = display.pub.brightness;
      entry.maxRaw = display.maxRaw;
      entry.controllable = display.pub.controllable
          && (display.backend == RuntimeBackend::Ddcutil || display.backend == RuntimeBackend::Backlight);
      if (!activeConfig.syncBrightnessOfAllMonitors) {
        const WaylandOutput* output = findOutputByConnector(wayland, display.connectorName);
        for (const auto& monitorOverride : activeConfig.monitorOverrides) {
          if (monitorOverride.match.empty()) {
            continue;
          }
          const bool matches = output != nullptr ? outputMatchesSelector(monitorOverride.match, *output)
                                                 : monitorOverride.match == display.connectorName;
          if (!matches) {
            continue;
          }
          if (!entry.dayOverride.has_value() && monitorOverride.scheduledDayBrightness.has_value()) {
            entry.dayOverride = monitorOverride.scheduledDayBrightness;
          }
          if (!entry.nightOverride.has_value() && monitorOverride.scheduledNightBrightness.has_value()) {
            entry.nightOverride = monitorOverride.scheduledNightBrightness;
          }
          if (entry.dayOverride.has_value() && entry.nightOverride.has_value()) {
            break;
          }
        }
      }
      out.push_back(std::move(entry));
    }
    return out;
  }

  void runSchedule() {
    scheduler.run(
        activeConfig, locationConfig, resolvedLatitude, resolvedLongitude, buildScheduledDisplays(),
        [this](const std::string& id, float value) {
          if (DisplayInternal* display = findInternal(id); display != nullptr) {
            setBrightness(display, value);
          }
        },
        [this] { runSchedule(); }
    );
  }

  void reload(const BrightnessConfig& config, const LocationConfig& location) {
    // Schedule target values must NOT trigger a display rebuild: rebuilding tears down the DDC
    // displays and the re-detect is async, so the new targets would only land on the next tick.
    auto stripScheduleValues = [](const BrightnessConfig& c) {
      BrightnessConfig copy = c;
      copy.scheduledDayBrightness = 0.0F;
      copy.scheduledNightBrightness = 0.0F;
      for (auto& monitorOverride : copy.monitorOverrides) {
        monitorOverride.scheduledDayBrightness.reset();
        monitorOverride.scheduledNightBrightness.reset();
      }
      return copy;
    };
    const bool structureChanged = stripScheduleValues(activeConfig) != stripScheduleValues(config);
    activeConfig = config;
    locationConfig = location;
    scheduler.clearLastScheduled();
    if (structureChanged) {
      rebuildState(true);
    }
    runSchedule();
  }

  void setResolvedCoordinates(std::optional<double> latitude, std::optional<double> longitude) {
    if (latitude.has_value() && !std::isfinite(*latitude)) {
      latitude.reset();
    }
    if (longitude.has_value() && !std::isfinite(*longitude)) {
      longitude.reset();
    }
    if (resolvedLatitude == latitude && resolvedLongitude == longitude) {
      return;
    }
    resolvedLatitude = latitude;
    resolvedLongitude = longitude;
    runSchedule();
  }

  void onOutputsChanged() { rebuildState(true); }

  void rebuildState(bool notify) {
    const auto oldPublic = publicDisplays;
    ++generation;

    clearBacklightWatches();
    removeDdcDisplays();
    updateSessionProxy();
    enumerateBacklights();
    rebuildPublic();
    scheduleDdcDetect();

    if (notify && oldPublic != publicDisplays && changeCallback) {
      changeCallback();
    }
  }

  void updateSessionProxy() {
    sessionProxy.reset();
    if (bus == nullptr) {
      return;
    }

    sessionPath = resolveSessionPath(bus->connection());
    sessionProxy = sdbus::createProxy(bus->connection(), kLogindBusName, sessionPath);
  }

  void clearBacklightWatches() {
    if (m_inotify.fd() >= 0) {
      for (auto& display : internals) {
        if (display.inotifyWd >= 0) {
          m_inotify.unwatch(display.inotifyWd);
          display.inotifyWd = -1;
        }
      }
    }
    std::erase_if(internals, [](const DisplayInternal& display) {
      return display.backend == RuntimeBackend::Backlight;
    });
  }

  void removeDdcDisplays() {
    std::erase_if(internals, [](const DisplayInternal& display) { return display.backend == RuntimeBackend::Ddcutil; });
    ddcWorker.cancelAll();
  }

  void enumerateBacklights() {
    const std::string backlightDir = "/sys/class/backlight";
    DIR* dir = ::opendir(backlightDir.c_str());
    if (dir == nullptr) {
      kLog.debug("no /sys/class/backlight directory");
      return;
    }

    std::unordered_map<std::string, BacklightCandidate> bestByConnector;
    while (auto* entry = ::readdir(dir)) {
      const std::string name = entry->d_name;
      if (name == "." || name == "..") {
        continue;
      }

      const std::string path = std::format("{}/{}", backlightDir, name);
      const int maxBrightness = sysfs::readInt(path + "/max_brightness");
      if (maxBrightness <= 0) {
        continue;
      }

      sysfs::ConnectorResolution resolution = sysfs::resolveConnector(path, wayland);
      std::string connectorName = resolution.connectorName;
      const WaylandOutput* output = findOutputByConnector(wayland, connectorName);

      // Honor an explicit output-to-backlight mapping when automatic DRM/sysfs connector discovery fails.
      if (!resolution.exactDrmMatch || connectorName.empty() || output == nullptr) {
        for (const auto& candidateOutput : wayland.outputs()) {
          if (!candidateOutput.done || candidateOutput.connectorName.empty()) {
            continue;
          }

          const auto explicitDevice = backlightDeviceForOutput(activeConfig, &candidateOutput);
          if (!explicitDevice.has_value() || sysfs::extractDeviceName(*explicitDevice) != name) {
            continue;
          }

          const BrightnessBackendPreference explicitPreference =
              backendPreferenceForOutput(activeConfig, &candidateOutput);
          if (explicitPreference == BrightnessBackendPreference::None
              || explicitPreference == BrightnessBackendPreference::Ddcutil) {
            continue;
          }

          connectorName = candidateOutput.connectorName;
          output = &candidateOutput;
          resolution.exactDrmMatch = false;
          kLog.info("using explicitly configured backlight '{}' for connector {}", name, connectorName);
          break;
        }
      }

      if (connectorName.empty() || output == nullptr) {
        kLog.debug("skipping backlight '{}' because it could not be matched to an active output", name);
        continue;
      }

      const BrightnessBackendPreference preference = backendPreferenceForOutput(activeConfig, output);
      if (preference == BrightnessBackendPreference::None || preference == BrightnessBackendPreference::Ddcutil) {
        continue;
      }

      if (const auto explicitDevice = backlightDeviceForOutput(activeConfig, output); explicitDevice.has_value()) {
        if (sysfs::extractDeviceName(*explicitDevice) != name) {
          kLog.debug(
              "skipping backlight '{}' for connector {} (explicit device '{}' configured)", name, connectorName,
              *explicitDevice
          );
          continue;
        }
      }

      DisplayInternal display;
      display.backend = RuntimeBackend::Backlight;
      display.maxRaw = maxBrightness;
      display.backlightName = name;
      display.sysfsPath = path;
      display.connectorName = connectorName;
      display.pub.id = !connectorName.empty() ? connectorName : name;
      display.pub.brightness = sysfs::readBrightness(path, maxBrightness);

      if (output != nullptr) {
        applyOutputMetadata(display.pub, *output);
      }
      if (display.pub.label.empty()) {
        display.pub.label = !connectorName.empty() ? connectorName : name;
      }

      const std::string backlightType = sysfs::readType(path);

      kLog.info(
          "found backlight candidate '{}' type='{}' current={:.0F}% connector={} match={}", name, backlightType,
          display.pub.brightness * 100.0F, display.connectorName.empty() ? "(none)" : display.connectorName,
          resolution.exactDrmMatch ? "exact" : "fallback"
      );
      BacklightCandidate candidate{
          .display = std::move(display),
          .exactDrmMatch = resolution.exactDrmMatch,
          .type = backlightType,
      };

      auto it = bestByConnector.find(connectorName);
      if (it == bestByConnector.end()) {
        bestByConnector.emplace(connectorName, std::move(candidate));
        continue;
      }

      if (sysfs::isBetterCandidate(
              {.exactDrmMatch = it->second.exactDrmMatch,
               .type = it->second.type,
               .backlightName = it->second.display.backlightName,
               .maxRaw = it->second.display.maxRaw},
              {.exactDrmMatch = candidate.exactDrmMatch,
               .type = candidate.type,
               .backlightName = candidate.display.backlightName,
               .maxRaw = candidate.display.maxRaw}
          )) {
        kLog.info(
            "preferring backlight '{}' over '{}' for connector {} (type='{}' exact={})",
            candidate.display.backlightName, it->second.display.backlightName, connectorName, candidate.type,
            candidate.exactDrmMatch
        );
        it->second = std::move(candidate);
      }
    }

    ::closedir(dir);

    for (auto& [connector, candidate] : bestByConnector) {
      if (m_inotify.fd() >= 0) {
        const std::string watchPath = candidate.display.sysfsPath + "/brightness";
        const auto wd = m_inotify.watch(watchPath.c_str(), IN_MODIFY);
        if (!wd.has_value()) {
          kLog.debug("inotify_add_watch failed for {}", watchPath);
        } else {
          candidate.display.inotifyWd = wd.value();
        }
      }
      kLog.info(
          "selected backlight '{}' type='{}' connector={} match={}", candidate.display.backlightName, candidate.type,
          connector, candidate.exactDrmMatch ? "exact" : "fallback"
      );
      internals.push_back(std::move(candidate.display));
    }
  }

  std::set<std::string> ddcConnectors() const {
    std::set<std::string> connectors;
    for (const auto& output : wayland.outputs()) {
      if (!output.done || output.connectorName.empty()) {
        continue;
      }
      const auto preference = backendPreferenceForOutput(activeConfig, &output);
      if (preference == BrightnessBackendPreference::None || preference == BrightnessBackendPreference::Backlight) {
        continue;
      }
      const bool hasBacklight = std::ranges::any_of(internals, [&output](const DisplayInternal& display) {
        return display.backend == RuntimeBackend::Backlight && display.connectorName == output.connectorName;
      });
      if (!hasBacklight || preference == BrightnessBackendPreference::Ddcutil) {
        connectors.insert(output.connectorName);
      }
    }
    return connectors;
  }

  void scheduleDdcDetect(std::chrono::milliseconds delay = {}, bool restartDiscovery = true) {
    std::shared_ptr<std::atomic<bool>> cancel;
    if (restartDiscovery) {
      ++discoveryEpoch;
      discoveryRetryCount = 0;
      discoveryExhausted = false;
      cancel = ddcWorker.restartDiscovery();
    }
    if (!activeConfig.enableDdcutil) {
      return;
    }
    const auto connectors = ddcConnectors();
    if (connectors.empty()) {
      return;
    }
    if (!process::commandExists("ddcutil")) {
      if (!warnedMissingDdcutil) {
        kLog.warn("brightness.enable_ddcutil is set but ddcutil is not installed");
        warnedMissingDdcutil = true;
      }
      return;
    }

    warnedMissingDdcutil = false;
    ddc::DetectJob job{
        .generation = generation,
        .discoveryEpoch = discoveryEpoch,
        .dueAt = std::chrono::steady_clock::now() + delay,
        .ignoreMmids = activeConfig.ddcutilIgnoreMmids,
        .connectors = connectors,
        .pinnedConnectors = pinnedConnectorByBus(activeConfig, wayland),
        .cancel = std::move(cancel),
    };
    for (const auto& display : internals) {
      if (display.backend == RuntimeBackend::Ddcutil) {
        if (!display.quarantined) {
          job.controlledDisplays.emplace(display.connectorName, display.ddcBus);
        }
        job.writeEpochs.emplace(std::pair{display.connectorName, display.ddcBus}, display.ddcWriteEpoch);
      }
    }
    ddcWorker.scheduleDetect(std::move(job));
  }

  std::set<std::string> missingDdcConnectors() const {
    auto connectors = ddcConnectors();
    std::erase_if(connectors, [this](const std::string& connector) {
      return std::ranges::any_of(internals, [&connector](const DisplayInternal& display) {
        return display.backend == RuntimeBackend::Ddcutil && display.connectorName == connector;
      });
    });
    return connectors;
  }

  void retryDdcDiscovery() {
    if (missingDdcConnectors().empty()) {
      return;
    }
    if (discoveryRetryCount == retryDelays.delays.size()) {
      discoveryExhausted = true;
      kLog.warn(
          "ddcutil discovery retries exhausted; a brightness command for a missing display or a Monitor tab rescan "
          "starts another attempt"
      );
      return;
    }
    const auto delay = retryDelays.delays[discoveryRetryCount++];
    kLog.debug("ddcutil discovery retry {} in {}ms", discoveryRetryCount, delay.count());
    scheduleDdcDetect(delay, false);
  }

  // A monitor that wakes without an output change sends no event, so once retries are exhausted a brightness request
  // that hits a missing DDC control restarts discovery. A null display means the request found no control at all.
  void rescanForMissingControl(const BrightnessDisplay* display) {
    if (!discoveryExhausted) {
      return;
    }
    const auto missing = missingDdcConnectors();
    if (display != nullptr ? !missing.contains(display->id) : missing.empty()) {
      return;
    }
    kLog.info("brightness requested with missing ddcutil controls; restarting discovery");
    scheduleDdcDetect();
  }

  void rebuildPublic() {
    publicDisplays.clear();
    publicDisplays.reserve(internals.size() + wayland.outputs().size());
    for (const auto& display : internals) {
      publicDisplays.push_back(display.pub);
    }

    for (const auto& output : wayland.outputs()) {
      if (!output.done || output.connectorName.empty()) {
        continue;
      }

      const bool hasDisplay = std::ranges::any_of(internals, [&output](const DisplayInternal& display) {
        return display.connectorName == output.connectorName;
      });
      if (hasDisplay) {
        continue;
      }

      publicDisplays.push_back(disabledDisplayForOutput(output));
    }
  }

  DisplayInternal* findInternal(const std::string& id) {
    for (auto& display : internals) {
      if (display.pub.id == id) {
        return &display;
      }
    }
    return nullptr;
  }

  const DisplayInternal* findInternal(const std::string& id) const {
    for (const auto& display : internals) {
      if (display.pub.id == id) {
        return &display;
      }
    }
    return nullptr;
  }

  void syncPublicDisplay(const DisplayInternal& display) {
    for (auto& pub : publicDisplays) {
      if (pub.id == display.pub.id) {
        pub = display.pub;
        return;
      }
    }
  }

  void setBrightness(DisplayInternal* display, float value) {
    value = std::clamp(value, activeConfig.minimumBrightness, 1.0F);
    switch (display->backend) {
    case RuntimeBackend::Backlight:
      setBacklightBrightness(*display, value);
      break;
    case RuntimeBackend::Ddcutil:
      setDdcBrightness(*display, value);
      break;
    }
  }

  void setBrightness(const std::string& displayId, float value) {
    if (activeConfig.syncBrightnessOfAllMonitors) {
      setAllBrightness(value);
      return;
    }

    DisplayInternal* display = findInternal(displayId);
    if (display == nullptr) {
      return;
    }
    setBrightness(display, value);
    scheduler.reanchor(display->pub.id, display->pub.brightness, locationConfig, resolvedLatitude, resolvedLongitude);
  }

  void setAllBrightness(float value) {
    for (auto& display : internals) {
      setBrightness(&display, value);
      scheduler.reanchor(display.pub.id, display.pub.brightness, locationConfig, resolvedLatitude, resolvedLongitude);
    }
  }

  void setBacklightBrightness(DisplayInternal& display, float value) {
    const auto rawValue = static_cast<std::uint32_t>(std::round(value * static_cast<float>(display.maxRaw)));
    const std::string& backlightName = display.backlightName.empty() ? display.pub.id : display.backlightName;
    if (sessionProxy != nullptr) {
      try {
        sessionProxy->callMethod("SetBrightness")
            .onInterface(kLogindSessionInterface)
            .withArguments(std::string("backlight"), backlightName, rawValue);
        display.pub.brightness = static_cast<float>(rawValue) / static_cast<float>(display.maxRaw);
        syncPublicDisplay(display);
        if (changeCallback) {
          changeCallback();
        }
        return;
      } catch (const sdbus::Error& e) {
        kLog.warn("SetBrightness failed for '{}' via '{}': {}", display.pub.id, backlightName, e.what());
      }
    }
    writeSysfsBacklight(display, rawValue);
  }

  bool writeSysfsBacklight(DisplayInternal& display, std::uint32_t rawValue) {
    const std::string brightnessPath = display.sysfsPath + "/brightness";
    std::ofstream file(brightnessPath);
    if (!file.is_open()) {
      kLog.warn("cannot open sysfs brightness file '{}'", brightnessPath);
      return false;
    }
    file << rawValue;
    file.close();
    if (file.fail()) {
      kLog.warn("failed to write brightness to '{}'", brightnessPath);
      return false;
    }
    display.pub.brightness = static_cast<float>(rawValue) / static_cast<float>(display.maxRaw);
    syncPublicDisplay(display);
    if (changeCallback) {
      changeCallback();
    }
    return true;
  }

  void setDdcBrightness(DisplayInternal& display, float value) {
    const auto now = std::chrono::steady_clock::now();
    if (display.quarantined && now < display.cooldownUntil) {
      kLog.debug("ddcutil write skipped for '{}' during cooldown", display.pub.id);
      return;
    }

    ++display.ddcWriteEpoch;
    const int targetRaw = static_cast<int>(std::round(value * static_cast<float>(display.maxRaw)));
    display.pub.brightness = sysfs::normalize(targetRaw, display.maxRaw);
    display.quarantined = false;
    syncPublicDisplay(display);
    if (changeCallback) {
      changeCallback();
    }

    brightness::DdcJob job{
        .generation = generation,
        .writeEpoch = display.ddcWriteEpoch,
        .displayId = display.pub.id,
        .bus = display.ddcBus,
        .targetRaw = targetRaw,
        .maxRaw = display.maxRaw,
    };

    ddcWorker.enqueueWrite(std::move(job));
  }

  void queueDdcRefreshes() {
    const auto now = std::chrono::steady_clock::now();
    std::vector<brightness::DdcJob> jobs;
    jobs.reserve(internals.size());

    for (const auto& display : internals) {
      if (display.backend != RuntimeBackend::Ddcutil) {
        continue;
      }
      if (display.quarantined && now < display.cooldownUntil) {
        continue;
      }

      jobs.push_back(
          brightness::DdcJob{
              .generation = generation,
              .writeEpoch = display.ddcWriteEpoch,
              .displayId = display.pub.id,
              .bus = display.ddcBus,
              .targetRaw = -1,
          }
      );
    }

    ddcWorker.enqueueRefreshes(jobs);
  }

  void handlePollEvents() {
    if (epollFd >= 0) {
      epoll_event events[8];
      const int count = epoll_wait(epollFd, events, 8, 0);
      for (int i = 0; i < count; ++i) {
        if (events[i].data.fd == m_inotify.fd()) {
          handleInotify();
        } else if (events[i].data.fd == ddcWorker.fd()) {
          processCompletions();
        }
      }
      return;
    }

    if (m_inotify.fd() >= 0) {
      handleInotify();
    }
  }

  void processCompletions() {
    std::queue<brightness::WorkerCompletion> ready = ddcWorker.drain();

    bool changed = false;
    while (!ready.empty()) {
      changed = applyCompletion(ready.front()) || changed;
      ready.pop();
    }

    if (changed) {
      rebuildPublic();
      if (changeCallback) {
        changeCallback();
      }
    }
  }

  bool applyCompletion(const brightness::WorkerCompletion& completion) {
    if (completion.generation != generation) {
      return false;
    }

    switch (completion.type) {
    case brightness::WorkerCompletion::Type::Detect:
      if (completion.discoveryEpoch != discoveryEpoch) {
        return false;
      }
      return applyDetectCompletion(completion);
    case brightness::WorkerCompletion::Type::Refresh:
    case brightness::WorkerCompletion::Type::Set:
      return applyDdcUpdateCompletion(completion);
    }
    return false;
  }

  bool applyDetectCompletion(const brightness::WorkerCompletion& completion) {
    const auto oldPublic = publicDisplays;

    const std::map<int, std::string> pins = pinnedConnectorByBus(activeConfig, wayland);
    const auto connectors = ddcConnectors();

    if (!completion.reportedDisplays.empty()) {
      for (const auto& [b, connectorName] : pins) {
        if (connectors.contains(connectorName) && !completion.reportedDisplays.contains({connectorName, b})) {
          kLog.warn("ddc_bus {} is pinned to connector '{}' but ddcutil did not report that bus", b, connectorName);
        }
      }
    }

    for (auto candidate : completion.candidates) {
      if (const auto pin = pins.find(candidate.bus); pin != pins.end()) {
        kLog.info(
            "ddcutil: bus {} reports connector '{}', pinned to '{}' as per config", candidate.bus,
            candidate.connectorName, pin->second
        );
        candidate.connectorName = pin->second;
      } else if (std::ranges::any_of(pins, [&candidate](const auto& entry) {
                   return entry.second == candidate.connectorName;
                 })) {
        kLog.warn(
            "ddcutil: ignoring bus {} because connector '{}' is pinned to another bus; pin this bus to its own "
            "connector with [brightness.monitor.<connector>] ddc_bus = {}",
            candidate.bus, candidate.connectorName, candidate.bus
        );
        continue;
      }

      const WaylandOutput* output = findOutputByConnector(wayland, candidate.connectorName);
      if (output == nullptr) {
        kLog.debug(
            "ddcutil: skipping bus {} because connector '{}' is not active", candidate.bus, candidate.connectorName
        );
        continue;
      }

      const BrightnessBackendPreference preference = backendPreferenceForOutput(activeConfig, output);
      if (preference == BrightnessBackendPreference::None || preference == BrightnessBackendPreference::Backlight) {
        continue;
      }

      const bool hasBacklight = std::ranges::any_of(internals, [&candidate](const DisplayInternal& display) {
        return display.backend == RuntimeBackend::Backlight && display.connectorName == candidate.connectorName;
      });
      if (hasBacklight && preference != BrightnessBackendPreference::Ddcutil) {
        continue;
      }

      const auto controlled = std::ranges::find_if(internals, [&candidate](const DisplayInternal& display) {
        return display.backend == RuntimeBackend::Ddcutil && display.connectorName == candidate.connectorName;
      });
      if (controlled != internals.end()) {
        if (controlled->ddcBus != candidate.bus
            && completion.reportedDisplays.contains({candidate.connectorName, controlled->ddcBus})) {
          kLog.warn(
              "ddcutil: ignoring bus {} because connector '{}' is already controlled; identical EDIDs hide which "
              "monitor this is, so pin it with [brightness.monitor.<connector>] ddc_bus = {}",
              candidate.bus, candidate.connectorName, candidate.bus
          );
          continue;
        }
        if (controlled->ddcBus != candidate.bus) {
          // A replacement bus invalidates jobs for the old device while retaining the connector identity.
          {
            ddcWorker.cancelDisplay(controlled->pub.id);
          }
          controlled->ddcBus = candidate.bus;
          ++controlled->ddcWriteEpoch;
          controlled->maxRaw = candidate.maxRaw;
          controlled->pub.brightness = sysfs::normalize(candidate.currentRaw, candidate.maxRaw);
        } else if (controlled->ddcWriteEpoch == candidate.writeEpoch) {
          controlled->maxRaw = candidate.maxRaw;
          controlled->pub.brightness = sysfs::normalize(candidate.currentRaw, candidate.maxRaw);
        }
        controlled->failureCount = 0;
        controlled->quarantined = false;
        controlled->cooldownUntil = {};
        continue;
      }

      DisplayInternal display;
      display.backend = RuntimeBackend::Ddcutil;
      display.connectorName = candidate.connectorName;
      display.ddcBus = candidate.bus;
      display.maxRaw = candidate.maxRaw;
      display.pub.id = candidate.connectorName;
      display.pub.brightness = sysfs::normalize(candidate.currentRaw, candidate.maxRaw);
      applyOutputMetadata(display.pub, *output);
      internals.push_back(std::move(display));

      kLog.info(
          "found ddcutil display connector={} bus={} current={:.0F}%", candidate.connectorName, candidate.bus,
          sysfs::normalize(candidate.currentRaw, candidate.maxRaw) * 100.0F
      );
    }

    rebuildPublic();
    retryDdcDiscovery();
    runSchedule();
    return oldPublic != publicDisplays;
  }

  bool applyDdcUpdateCompletion(const brightness::WorkerCompletion& completion) {
    DisplayInternal* display = findInternal(completion.displayId);
    if (display == nullptr || display->backend != RuntimeBackend::Ddcutil || display->ddcBus != completion.bus) {
      return false;
    }

    if (completion.writeEpoch != display->ddcWriteEpoch) {
      kLog.debug(
          "ddcutil {} completion for '{}' ignored (stale epoch {} vs {})",
          completion.type == brightness::WorkerCompletion::Type::Set ? "write" : "refresh", completion.displayId,
          completion.writeEpoch, display->ddcWriteEpoch
      );
      return false;
    }

    const float oldBrightness = display->pub.brightness;
    if (completion.success && completion.maxRaw > 0 && completion.currentRaw >= 0) {
      display->failureCount = 0;
      display->quarantined = false;
      display->cooldownUntil = {};
      display->maxRaw = completion.maxRaw;
      display->pub.brightness = sysfs::normalize(completion.currentRaw, completion.maxRaw);
      syncPublicDisplay(*display);
      return std::abs(display->pub.brightness - oldBrightness) > 0.001F;
    }

    // Forget the scheduled-dedup record so the next scheduled apply retries the failed write.
    scheduler.clearLastScheduled(display->pub.id);
    ++display->failureCount;
    if (display->failureCount >= kDdcFailureThreshold) {
      display->quarantined = true;
      display->cooldownUntil = std::chrono::steady_clock::now() + kDdcFailureCooldown;
      kLog.warn(
          "ddcutil {} failed for '{}' {} times; cooling down for {}s",
          completion.type == brightness::WorkerCompletion::Type::Set ? "write" : "refresh", display->pub.id,
          display->failureCount, kDdcFailureCooldown.count()
      );
    } else {
      kLog.warn(
          "ddcutil {} failed for '{}': {}",
          completion.type == brightness::WorkerCompletion::Type::Set ? "write" : "refresh", display->pub.id,
          StringUtils::trim(completion.detail)
      );
    }

    return false;
  }

  void handleInotify() {
    if (m_inotify.fd() < 0) {
      return;
    }

    bool changed = false;

    m_inotify.drain([this, &changed](const inotify_event* event) {
      for (auto& display : internals) {
        if (display.backend != RuntimeBackend::Backlight || display.inotifyWd != event->wd) {
          continue;
        }

        const float newBrightness = sysfs::readBrightness(display.sysfsPath, display.maxRaw);
        if (std::abs(newBrightness - display.pub.brightness) > 0.001F) {
          display.pub.brightness = newBrightness;
          syncPublicDisplay(display);
          changed = true;
        }
        break;
      }
    });

    if (changed && changeCallback) {
      changeCallback();
    }
  }

  const BrightnessDisplay* findByOutput(wl_output* output) const {
    if (output == nullptr) {
      return nullptr;
    }

    const WaylandOutput* wlOutput = nullptr;
    for (const auto& candidate : wayland.outputs()) {
      if (candidate.output == output) {
        wlOutput = &candidate;
        break;
      }
    }
    if (wlOutput == nullptr) {
      return nullptr;
    }

    for (const auto& display : internals) {
      if (display.connectorName != wlOutput->connectorName) {
        continue;
      }
      for (const auto& pub : publicDisplays) {
        if (pub.id == display.pub.id) {
          return &pub;
        }
      }
    }

    return nullptr;
  }
};

BrightnessService::BrightnessService(
    SystemBus* bus, CompositorPlatform& platform, const BrightnessConfig& config, const LocationConfig& location,
    BrightnessDdcRetryDelays retryDelays, BrightnessScheduleTiming timing, BrightnessClockFn clockFn
)
    : m_impl(new Impl(bus, platform, config, location, retryDelays, timing, std::move(clockFn))) {
  m_impl->rebuildState(false);
  m_impl->runSchedule();
}

BrightnessService::~BrightnessService() { delete m_impl; }

const std::vector<BrightnessDisplay>& BrightnessService::displays() const noexcept { return m_impl->publicDisplays; }

const BrightnessDisplay* BrightnessService::findDisplay(const std::string& id) const {
  for (const auto& display : m_impl->publicDisplays) {
    if (display.id == id) {
      return &display;
    }
  }
  return nullptr;
}

const BrightnessDisplay* BrightnessService::findByOutput(wl_output* output) const {
  return m_impl->findByOutput(output);
}

bool BrightnessService::available() const noexcept {
  return std::ranges::any_of(m_impl->publicDisplays, [](const BrightnessDisplay& display) {
    return display.controllable;
  });
}

void BrightnessService::setBrightness(const std::string& displayId, float value) {
  m_impl->setBrightness(displayId, value);
}

void BrightnessService::setAllBrightness(float value) { m_impl->setAllBrightness(value); }

void BrightnessService::requestDdcRefresh() { m_impl->queueDdcRefreshes(); }

void BrightnessService::requestDdcRescan() { m_impl->scheduleDdcDetect(); }

void BrightnessService::reload(const BrightnessConfig& config, const LocationConfig& location) {
  m_impl->reload(config, location);
}

void BrightnessService::onOutputsChanged() { m_impl->onOutputsChanged(); }

void BrightnessService::setResolvedCoordinates(std::optional<double> latitude, std::optional<double> longitude) {
  m_impl->setResolvedCoordinates(latitude, longitude);
}

void BrightnessService::registerIpc(IpcService& ipc, const std::function<void(BatchChangePhase)>& onBatchChange) {
  auto resolveTargets = [this,
                         &ipc](std::string_view token, std::vector<std::string>& ids, std::string& error) -> bool {
    if (!available()) {
      m_impl->rescanForMissingControl(nullptr);
      error = "error: brightness control unavailable\n";
      return false;
    }

    auto appendUnique = [&ids](const std::string& id) {
      if (!std::ranges::contains(ids, id)) {
        ids.push_back(id);
      }
    };

    if (token.empty() || token == "current") {
      // A bar widget gesture means the monitor that widget is on, not wherever focus happens to be.
      wl_output* output = nullptr;
      if (const auto& context = ipc.invocationContext(); context.has_value()) {
        output = context->output;
      }
      if (output == nullptr) {
        output = m_impl->platform.activeToplevelOutput();
      }
      if (output == nullptr) {
        output = m_impl->platform.preferredInteractiveOutput();
      }
      if (output == nullptr) {
        error = "error: could not resolve the current output\n";
        return false;
      }
      const auto* display = findByOutput(output);
      if (display == nullptr) {
        error = "error: current output has no brightness control\n";
        return false;
      }
      if (!display->controllable) {
        m_impl->rescanForMissingControl(display);
      }
      appendUnique(display->id);
      return true;
    }

    if (token == "all" || token == "*") {
      for (const auto& display : displays()) {
        if (display.controllable) {
          appendUnique(display.id);
        }
      }
      return !ids.empty();
    }

    if (const auto* display = findDisplay(std::string(token)); display != nullptr) {
      if (!display->controllable) {
        m_impl->rescanForMissingControl(display);
        error = "error: brightness target '" + std::string(token) + "' has no brightness control\n";
        return false;
      }
      appendUnique(display->id);
      return true;
    }

    for (const auto& output : m_impl->wayland.outputs()) {
      if (!outputMatchesSelector(std::string(token), output)) {
        continue;
      }
      if (const auto* display = findByOutput(output.output); display != nullptr) {
        if (!display->controllable) {
          m_impl->rescanForMissingControl(display);
          continue;
        }
        appendUnique(display->id);
      }
    }

    if (!ids.empty()) {
      return true;
    }

    error = "error: unknown brightness target '" + std::string(token) + "'";
    if (available()) {
      error += " (available: " + joinBrightnessDisplayIds(*this) + ")";
    }
    error += '\n';
    return false;
  };

  auto applyToTargets = [this, resolveTargets, onBatchChange](const std::string& target, auto&& apply) -> std::string {
    std::vector<std::string> ids;
    std::string error;
    if (!resolveTargets(target, ids, error)) {
      return error;
    }

    const bool isBatch = ids.size() > 1 && onBatchChange;
    if (isBatch) {
      onBatchChange(BatchChangePhase::Begin);
    }

    for (const auto& id : ids) {
      const auto* display = findDisplay(id);
      if (display == nullptr || !display->controllable) {
        continue;
      }
      apply(*display);
    }

    if (isBatch) {
      onBatchChange(BatchChangePhase::End);
    }
    return "ok\n";
  };

  ipc.bind(noctalia::cli::msg::brightnessSet, [this, applyToTargets](const std::string& args) -> std::string {
    const auto parts = noctalia::ipc::splitWords(args);
    if (parts.empty() || parts.size() > 2) {
      return "error: brightness-set requires <value> or <target> <value>\n";
    }

    std::string target = "current";
    std::string valueToken = parts[0];
    if (parts.size() == 2) {
      target = parts[0];
      valueToken = parts[1];
    }

    const auto amount = noctalia::ipc::parseNormalizedOrPercent(valueToken);
    if (!amount.has_value()) {
      return "error: invalid brightness value (use percent like 65 or 65%, or normalized like 0.65)\n";
    }

    return applyToTargets(target, [this, amount](const BrightnessDisplay& display) {
      setBrightness(display.id, *amount);
    });
  });

  auto registerDeltaHandler = [this, &ipc, applyToTargets](const noctalia::cli::Command& command, float direction) {
    const std::string_view commandName = command.name;
    ipc.bind(command, [this, applyToTargets, commandName, direction](const std::string& args) -> std::string {
      const auto parts = noctalia::ipc::splitWords(args);
      if (parts.size() > 2) {
        return "error: " + std::string(commandName) + " accepts at most [target] [step]\n";
      }

      std::string target = "current";
      std::optional<float> step = kDefaultBrightnessStep;
      if (parts.size() == 1) {
        const auto maybeStep = noctalia::ipc::parseNormalizedOrPercent(parts[0]);
        if (maybeStep.has_value()) {
          step = maybeStep;
        } else {
          target = parts[0];
        }
      } else if (parts.size() == 2) {
        target = parts[0];
        step = noctalia::ipc::parseNormalizedOrPercent(parts[1]);
      }

      if (!step.has_value()) {
        return "error: invalid brightness step (use percent like 5 or 5%, or normalized like 0.05)\n";
      }

      return applyToTargets(target, [this, step, direction](const BrightnessDisplay& display) {
        setBrightness(display.id, display.brightness + direction * *step);
      });
    });
  };

  registerDeltaHandler(noctalia::cli::msg::brightnessUp, 1.0F);
  registerDeltaHandler(noctalia::cli::msg::brightnessDown, -1.0F);

  ipc.bind(
      noctalia::cli::msg::brightnessListBacklightDevices,
      [](const std::string& /*args*/) -> std::string {
        const std::string backlightDir = "/sys/class/backlight";
        DIR* dir = ::opendir(backlightDir.c_str());
        if (dir == nullptr) {
          return "error: no backlight devices available\n";
        }
        std::string result;
        while (auto* entry = ::readdir(dir)) {
          const std::string name = entry->d_name;
          if (name == "." || name == "..") {
            continue;
          }
          result += name + "\n";
        }
        ::closedir(dir);
        return result.empty() ? "error: no backlight devices available\n" : result;
      },
      IpcService::HandlerOptions{.actionEditorVisibility = IpcService::ActionEditorVisibility::Hidden}
  );
}

void BrightnessService::setChangeCallback(ChangeCallback callback) { m_impl->changeCallback = std::move(callback); }

bool BrightnessService::lastChangeWasScheduled() const noexcept { return m_impl->scheduler.scheduledWriteActive(); }

int BrightnessService::watchFd() const noexcept {
  return m_impl->epollFd >= 0 ? m_impl->epollFd : m_impl->m_inotify.fd();
}

void BrightnessService::dispatchWatch() { m_impl->handlePollEvents(); }
