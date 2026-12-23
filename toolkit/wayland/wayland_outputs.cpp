#include "wayland/wayland_outputs.h"

#include "core/log.h"
#include "xdg-output-unstable-v1-client-protocol.h"

#include <algorithm>
#include <format>
#include <utility>
#include <wayland-client.h>

namespace {

  constexpr std::uint32_t kXdgOutputManagerVersion = 3;
  constexpr std::uint32_t kOutputVersion = 4;

  constexpr Logger kLog("wayland");

  wayland::DetectedScale detectOutputScale(const WaylandOutput& output) {
    return wayland::detectScaleFromDimensions(output.width, output.height, output.logicalWidth, output.logicalHeight);
  }

  std::string outputLabel(const WaylandOutput& output) {
    if (!output.connectorName.empty()) {
      return output.connectorName;
    }
    return std::format("#{}", output.name);
  }

  void recomputeConfiguredScale(WaylandOutput& out) {
    const wayland::DetectedScale detected = detectOutputScale(out);
    const double detectedFactor = detected.available ? detected.scale : 0.0;
    out.configuredScaleNumerator =
        wayland::resolveConfiguredScaleNumerator(out.headScaleFactor, detectedFactor, out.scale);
  }

} // namespace

struct WaylandOutputs::Events {
  static void geometry(
      void* data, wl_output* wlOut, int32_t /*x*/, int32_t /*y*/, int32_t /*physW*/, int32_t /*physH*/,
      int32_t /*subpixel*/, const char* /*make*/, const char* /*model*/, int32_t transform
  ) {
    auto* out = static_cast<WaylandOutputs*>(data)->findMutable(wlOut);
    if (out != nullptr) {
      out->transform = transform;
    }
  }

  static void mode(void* data, wl_output* wlOut, uint32_t flags, int32_t w, int32_t h, int32_t /*refresh*/) {
    if ((flags & WL_OUTPUT_MODE_CURRENT) == 0) {
      return;
    }
    auto* out = static_cast<WaylandOutputs*>(data)->findMutable(wlOut);
    if (out != nullptr) {
      out->width = w;
      out->height = h;
      recomputeConfiguredScale(*out);
    }
  }

  static void done(void* data, wl_output* wlOut) {
    auto* self = static_cast<WaylandOutputs*>(data);
    auto* out = self->findMutable(wlOut);
    if (out == nullptr) {
      return;
    }
    // A hot-plugged output's first done precedes its xdg-output logical size.
    if (out->xdgOutput != nullptr && out->logicalWidth <= 0) {
      return;
    }
    out->done = true;
    self->notifyChanged();
  }

  static void scale(void* data, wl_output* wlOut, int32_t factor) {
    auto* out = static_cast<WaylandOutputs*>(data)->findMutable(wlOut);
    if (out != nullptr) {
      out->scale = factor;
      recomputeConfiguredScale(*out);
    }
  }

  static void name(void* data, wl_output* wlOut, const char* name) {
    auto* self = static_cast<WaylandOutputs*>(data);
    auto* out = self->findMutable(wlOut);
    if (out != nullptr && name != nullptr) {
      const std::string nextName = name;
      if (out->connectorName == nextName) {
        return;
      }
      out->connectorName = nextName;
      self->applyMetadata();

      // The change callback can re-enter dispatch and reallocate m_outputs.
      out = self->findMutable(wlOut);
      if (out != nullptr && out->done) {
        self->notifyChanged();
      }
    }
  }

  static void description(void* data, wl_output* wlOut, const char* desc) {
    auto* out = static_cast<WaylandOutputs*>(data)->findMutable(wlOut);
    if (out != nullptr) {
      out->description = desc;
    }
  }

  static void xdgLogicalPosition(void* data, zxdg_output_v1* xdgOutput, int32_t x, int32_t y) {
    auto* out = static_cast<WaylandOutputs*>(data)->findByXdg(xdgOutput);
    if (out != nullptr) {
      out->logicalX = x;
      out->logicalY = y;
    }
  }

  static void xdgLogicalSize(void* data, zxdg_output_v1* xdgOutput, int32_t w, int32_t h) {
    auto* out = static_cast<WaylandOutputs*>(data)->findByXdg(xdgOutput);
    if (out != nullptr) {
      out->logicalWidth = w;
      out->logicalHeight = h;
      recomputeConfiguredScale(*out);
    }
  }

  static void xdgDone(void* data, zxdg_output_v1* xdgOutput) {
    auto* self = static_cast<WaylandOutputs*>(data);
    auto* out = self->findByXdg(xdgOutput);
    if (out != nullptr) {
      out->done = true;
      self->notifyChanged();
    }
  }

  static void xdgName(void* /*data*/, zxdg_output_v1* /*xdgOutput*/, const char* /*name*/) {}

  static void xdgDescription(void* /*data*/, zxdg_output_v1* /*xdgOutput*/, const char* /*desc*/) {}

  static constexpr wl_output_listener kOutputListener = {
      .geometry = geometry,
      .mode = mode,
      .done = done,
      .scale = scale,
      .name = name,
      .description = description,
  };

  static constexpr zxdg_output_v1_listener kXdgOutputListener = {
      .logical_position = xdgLogicalPosition,
      .logical_size = xdgLogicalSize,
      .done = xdgDone,
      .name = xdgName,
      .description = xdgDescription,
  };
};

void WaylandOutputs::bindGlobal(
    wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version
) {
  if (interface == zxdg_output_manager_v1_interface.name) {
    const auto bindVersion = std::min(version, kXdgOutputManagerVersion);
    m_xdgOutputManager = static_cast<zxdg_output_manager_v1*>(
        wl_registry_bind(registry, name, &zxdg_output_manager_v1_interface, bindVersion)
    );
    return;
  }

  if (interface == wl_output_interface.name) {
    const auto bindVersion = std::min(version, kOutputVersion);
    auto* output = static_cast<wl_output*>(wl_registry_bind(registry, name, &wl_output_interface, bindVersion));
    m_outputs.push_back(WaylandOutput{.name = name, .output = output});
    wl_output_add_listener(output, &Events::kOutputListener, this);
    if (m_xdgOutputManager != nullptr) {
      auto* xdgOut = zxdg_output_manager_v1_get_xdg_output(m_xdgOutputManager, output);
      m_outputs.back().xdgOutput = xdgOut;
      zxdg_output_v1_add_listener(xdgOut, &Events::kXdgOutputListener, this);
    }
  }
}

void WaylandOutputs::removeGlobal(std::uint32_t name) {
  const auto it = std::ranges::find(m_outputs, name, &WaylandOutput::name);
  if (it == m_outputs.end()) {
    return;
  }

  if (it->xdgOutput != nullptr) {
    zxdg_output_v1_destroy(it->xdgOutput);
  }
  if (wl_output_get_version(it->output) >= WL_OUTPUT_RELEASE_SINCE_VERSION) {
    wl_output_release(it->output);
  } else {
    wl_output_destroy(it->output);
  }
  m_outputs.erase(it);
  notifyChanged();
}

void WaylandOutputs::release() {
  for (const auto& output : m_outputs) {
    if (output.xdgOutput != nullptr) {
      zxdg_output_v1_destroy(output.xdgOutput);
    }
    wl_output_destroy(output.output);
  }
  m_outputs.clear();

  if (m_xdgOutputManager != nullptr) {
    zxdg_output_manager_v1_destroy(m_xdgOutputManager);
    m_xdgOutputManager = nullptr;
  }
}

void WaylandOutputs::setChangeCallback(ChangeCallback callback) { m_changeCallback = std::move(callback); }

void WaylandOutputs::setMetadataSource(MetadataSource source) { m_metadataSource = std::move(source); }

void WaylandOutputs::applyMetadata() {
  if (!m_metadataSource) {
    return;
  }
  bool changed = false;
  for (const WaylandOutputMetadata& info : m_metadataSource()) {
    if (info.connectorName.empty()) {
      continue;
    }
    const auto it = std::ranges::find(m_outputs, info.connectorName, &WaylandOutput::connectorName);
    if (it == m_outputs.end()) {
      continue;
    }
    if (it->make != info.make || it->model != info.model || it->serialNumber != info.serialNumber) {
      it->make = info.make;
      it->model = info.model;
      it->serialNumber = info.serialNumber;
      changed = true;
    }
    it->headScaleFactor = info.scaleFactor;
    if (it->headTransform != info.transform) {
      it->headTransform = info.transform;
      changed = true;
    }
    const std::int32_t previousNumerator = it->configuredScaleNumerator;
    recomputeConfiguredScale(*it);
    if (it->configuredScaleNumerator != previousNumerator) {
      changed = true;
    }
  }
  if (changed) {
    notifyChanged();
  }
}

const WaylandOutput* WaylandOutputs::find(const wl_output* output) const noexcept {
  const auto it = std::ranges::find(m_outputs, output, &WaylandOutput::output);
  return it != m_outputs.end() ? &*it : nullptr;
}

WaylandOutput* WaylandOutputs::findMutable(const wl_output* output) noexcept {
  const auto it = std::ranges::find(m_outputs, output, &WaylandOutput::output);
  return it != m_outputs.end() ? &*it : nullptr;
}

WaylandOutput* WaylandOutputs::findByXdg(const zxdg_output_v1* xdgOutput) noexcept {
  const auto it = std::ranges::find(m_outputs, xdgOutput, &WaylandOutput::xdgOutput);
  return it != m_outputs.end() ? &*it : nullptr;
}

void WaylandOutputs::notifyChanged() const {
  if (m_changeCallback) {
    m_changeCallback();
  }
}

void WaylandOutputs::logSummary() const {
  for (const auto& output : m_outputs) {
    const wayland::DetectedScale detectedScale = detectOutputScale(output);
    if (detectedScale.available) {
      kLog.info(
          "output {} global={} wl_scale={} detected_fractional_scale={:.3F} logical={}x{} mode={}x{} orientation={} "
          "desc=\"{}\"",
          outputLabel(output), output.name, output.scale, detectedScale.scale, output.logicalWidth,
          output.logicalHeight, output.width, output.height, detectedScale.rotated ? "rotated" : "normal",
          output.description
      );
    } else {
      kLog.info(
          "output {} global={} wl_scale={} detected_fractional_scale=unavailable logical={}x{} mode={}x{} desc=\"{}\"",
          outputLabel(output), output.name, output.scale, output.logicalWidth, output.logicalHeight, output.width,
          output.height, output.description
      );
    }
  }
}
