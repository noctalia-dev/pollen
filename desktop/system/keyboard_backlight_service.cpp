#include "system/keyboard_backlight_service.h"

#include "core/log.h"
#include "dbus/system_bus.h"
#include "ipc/ipc_service.h"
#include "util/clamp.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <sdbus-c++/IProxy.h>
#include <sdbus-c++/Types.h>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

  constexpr Logger kLog("keyboard-backlight");

  const sdbus::ServiceName kUpowerBusName{"org.freedesktop.UPower"};
  const sdbus::ObjectPath kUpowerPath{"/org/freedesktop/UPower"};
  constexpr auto kUpowerInterface = "org.freedesktop.UPower";
  constexpr auto kKbdBacklightInterface = "org.freedesktop.UPower.KbdBacklight";
  constexpr std::string_view kKbdBacklightPathPrefix = "/org/freedesktop/UPower/KbdBacklight/";
  constexpr int kKbdBacklightStepPercent = 5;

  bool isKbdBacklightPath(const sdbus::ObjectPath& path) {
    return std::string_view{path}.starts_with(kKbdBacklightPathPrefix);
  }

  std::optional<int> parseInt(std::string_view s) {
    int value = 0;
    const auto result = std::from_chars(s.data(), s.data() + s.size(), value);
    if (result.ec == std::errc() && result.ptr == s.data() + s.size()) {
      return value;
    }
    return std::nullopt;
  }

  // Raw quanta for one device from a percentage of its maximum, floored at one quantum so
  // LEDs with a small maximum range still move.
  int keyboardBacklightStepQuanta(int stepPercent, int maxBrightness) {
    if (stepPercent == 0) {
      return 0;
    }
    const int percent = stepPercent > 0 ? stepPercent : -stepPercent;
    const int magnitude = std::max(1, static_cast<int>(std::round(percent / 100.0 * maxBrightness)));
    return stepPercent > 0 ? magnitude : -magnitude;
  }

} // namespace

struct KeyboardBacklightService::Device {
  std::string path;
  std::unique_ptr<sdbus::IProxy> proxy;
  int brightness = 0;
  int maxBrightness = 0;
};

KeyboardBacklightService::KeyboardBacklightService(SystemBus& bus) : m_bus(bus) {
  m_upowerProxy = sdbus::createProxy(m_bus.connection(), kUpowerBusName, kUpowerPath);
  m_upowerProxy->uponSignal("DeviceAdded").onInterface(kUpowerInterface).call([this](const sdbus::ObjectPath& path) {
    if (isKbdBacklightPath(path)) {
      rescanDevices();
    }
  });
  m_upowerProxy->uponSignal("DeviceRemoved").onInterface(kUpowerInterface).call([this](const sdbus::ObjectPath& path) {
    if (isKbdBacklightPath(path)) {
      rescanDevices();
    }
  });
  rescanDevices();
}

KeyboardBacklightService::~KeyboardBacklightService() = default;

void KeyboardBacklightService::rescanDevices() {
  std::vector<sdbus::ObjectPath> paths;
  try {
    m_upowerProxy->callMethod("EnumerateKbdBacklights").onInterface(kUpowerInterface).storeResultsTo(paths);
  } catch (const sdbus::Error& e) {
    kLog.warn("failed to enumerate keyboard backlights: {}", e.what());
    return;
  }

  std::vector<std::unique_ptr<Device>> devices;
  devices.reserve(paths.size());
  for (const auto& path : paths) {
    try {
      auto device = std::make_unique<Device>();
      device->path = path;
      device->proxy = sdbus::createProxy(m_bus.connection(), kUpowerBusName, path);
      device->proxy->callMethod("GetMaxBrightness")
          .onInterface(kKbdBacklightInterface)
          .storeResultsTo(device->maxBrightness);
      device->proxy->callMethod("GetBrightness").onInterface(kKbdBacklightInterface).storeResultsTo(device->brightness);
      if (device->maxBrightness < 0) {
        kLog.warn("keyboard backlight {} reported invalid maximum {}", device->path, device->maxBrightness);
        continue;
      }
      device->brightness = util::clampOrdered(device->brightness, 0, device->maxBrightness);

      const std::string devicePath = device->path;
      device->proxy->uponSignal("BrightnessChanged")
          .onInterface(kKbdBacklightInterface)
          .call([this, devicePath](int32_t value) {
            const auto it = std::ranges::find_if(m_devices, [&devicePath](const auto& candidate) {
              return candidate->path == devicePath;
            });
            if (it == m_devices.end()) {
              return;
            }
            auto& changed = **it;
            const int brightness = util::clampOrdered<int>(value, 0, changed.maxBrightness);
            if (brightness == changed.brightness) {
              return;
            }
            changed.brightness = brightness;
            publishBrightness(changed);
          });
      devices.push_back(std::move(device));
    } catch (const sdbus::Error& e) {
      kLog.warn("failed to initialize keyboard backlight {}: {}", std::string(path), e.what());
    }
  }

  m_devices = std::move(devices);
  if (m_devices.empty()) {
    m_brightness = 0;
    m_maxBrightness = 0;
    kLog.info("no keyboard backlights available");
    return;
  }

  m_brightness = m_devices.front()->brightness;
  m_maxBrightness = m_devices.front()->maxBrightness;
  kLog.info("keyboard backlight service active ({} device(s))", m_devices.size());
}

void KeyboardBacklightService::publishBrightness(const Device& device) {
  m_brightness = device.brightness;
  m_maxBrightness = device.maxBrightness;
  if (m_changeCallback) {
    m_changeCallback();
  }
}

bool KeyboardBacklightService::setBrightness(Device& device, int value) {
  const int clamped = util::clampOrdered(value, 0, device.maxBrightness);
  try {
    device.proxy->callMethod("SetBrightness").onInterface(kKbdBacklightInterface).withArguments(clamped);
  } catch (const sdbus::Error& e) {
    kLog.warn("failed to set keyboard backlight {}: {}", device.path, e.what());
    return false;
  }
  if (device.brightness != clamped) {
    device.brightness = clamped;
    publishBrightness(device);
  }
  return true;
}

bool KeyboardBacklightService::setPercent(int percent) {
  bool success = true;
  for (auto& device : m_devices) {
    const int raw = static_cast<int>(std::round(percent / 100.0 * device->maxBrightness));
    if (!setBrightness(*device, raw)) {
      success = false;
    }
  }
  return success;
}

bool KeyboardBacklightService::adjustBrightness(int stepPercent) {
  bool success = true;
  for (auto& device : m_devices) {
    if (!setBrightness(*device, device->brightness + keyboardBacklightStepQuanta(stepPercent, device->maxBrightness))) {
      success = false;
    }
  }
  return success;
}

bool KeyboardBacklightService::toggleBrightness() {
  bool success = true;
  for (auto& device : m_devices) {
    if (!setBrightness(*device, device->brightness > 0 ? 0 : device->maxBrightness)) {
      success = false;
    }
  }
  return success;
}

void KeyboardBacklightService::setChangeCallback(ChangeCallback callback) { m_changeCallback = std::move(callback); }

void KeyboardBacklightService::registerIpc(IpcService& ipc) {
  auto apply = [this](auto change) -> IpcService::Result {
    if (!available()) {
      return std::unexpected("keyboard backlight unavailable");
    }
    if (!change()) {
      return std::unexpected("failed to set keyboard backlight");
    }
    return {};
  };

  ipc.bind(
      pollen::desktop::cli::msg::keyboardBacklightSet,
      [this, apply](const IpcService::Args& args) -> IpcService::Result {
        const auto parsed = parseInt(args.positionals.front());
        if (!parsed.has_value() || *parsed < 0 || *parsed > 100) {
          return std::unexpected("invalid keyboard backlight value (use 0-100 for percentage)");
        }
        return apply([this, parsed] { return setPercent(*parsed); });
      }
  );
  ipc.bind(pollen::desktop::cli::msg::keyboardBacklightUp, [this, apply](const IpcService::Args&) {
    return apply([this] { return adjustBrightness(kKbdBacklightStepPercent); });
  });
  ipc.bind(pollen::desktop::cli::msg::keyboardBacklightDown, [this, apply](const IpcService::Args&) {
    return apply([this] { return adjustBrightness(-kKbdBacklightStepPercent); });
  });
  ipc.bind(pollen::desktop::cli::msg::keyboardBacklightToggle, [this, apply](const IpcService::Args&) {
    return apply([this] { return toggleBrightness(); });
  });
}
