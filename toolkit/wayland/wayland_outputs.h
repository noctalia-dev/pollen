#pragma once

#include "wayland/output_scale.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct wl_output;
struct wl_registry;
struct zxdg_output_manager_v1;
struct zxdg_output_v1;

struct WaylandOutput {
  std::uint32_t name = 0;
  std::string connectorName;
  std::string description;
  // Supplied by an output metadata extension (wl_output has no serial); empty otherwise.
  std::string make;
  std::string model;
  std::string serialNumber;
  wl_output* output = nullptr;
  std::int32_t scale = 1;
  std::int32_t width = 0;
  std::int32_t height = 0;
  std::int32_t logicalWidth = 0;
  std::int32_t logicalHeight = 0;
  std::int32_t logicalX = 0;
  std::int32_t logicalY = 0;
  std::int32_t transform = 0;
  // Transform from an output metadata extension, when it publishes one for this output.
  std::optional<std::int32_t> headTransform;
  zxdg_output_v1* xdgOutput = nullptr;
  bool done = false;
  // Fixed scale factor from an output metadata extension (0 == not reported).
  double headScaleFactor = 0.0;
  // Canonical published render scale as a /120 numerator (120 == 1.0). Resolved
  // from metadata scale, then mode/logical ratio, then integer wl_output.scale.
  std::int32_t configuredScaleNumerator = wayland::kScaleNumeratorBase;

  float configuredScale() const noexcept {
    return static_cast<float>(configuredScaleNumerator) / static_cast<float>(wayland::kScaleNumeratorBase);
  }

  std::int32_t effectiveTransform() const noexcept { return headTransform.value_or(transform); }

  std::int32_t effectiveLogicalWidth() const noexcept {
    if (logicalWidth > 0) {
      return logicalWidth;
    }
    if (width <= 0 || scale <= 0) {
      return 0;
    }
    const std::int32_t scaled = width / scale;
    return scaled > 0 ? scaled : 1;
  }

  std::int32_t effectiveLogicalHeight() const noexcept {
    if (logicalHeight > 0) {
      return logicalHeight;
    }
    if (height <= 0 || scale <= 0) {
      return 0;
    }
    const std::int32_t scaled = height / scale;
    return scaled > 0 ? scaled : 1;
  }

  // Logical length in buffer pixels at the configured (possibly fractional) scale.
  std::int32_t toPixels(float logical) const noexcept {
    return static_cast<std::int32_t>(std::ceil(logical * configuredScale()));
  }

  // Displayed (post-transform) pixel size of a full-output buffer.
  std::int32_t effectivePixelWidth() const noexcept { return toPixels(static_cast<float>(effectiveLogicalWidth())); }
  std::int32_t effectivePixelHeight() const noexcept { return toPixels(static_cast<float>(effectiveLogicalHeight())); }

  bool hasUsableGeometry() const noexcept { return effectiveLogicalWidth() > 0 && effectiveLogicalHeight() > 0; }
};

// Output metadata an extension publishes per connector name (e.g. from wlr-output-management heads).
struct WaylandOutputMetadata {
  std::string connectorName;
  std::string make;
  std::string model;
  std::string serialNumber;
  // Fixed scale factor (0 == not reported).
  double scaleFactor = 0.0;
  std::optional<std::int32_t> transform;
};

// The connected outputs with their merged wl_output, xdg-output and extension metadata. Iterates like a
// container of WaylandOutput. An event dispatch can invalidate iterators and WaylandOutput pointers.
class WaylandOutputs {
public:
  using ChangeCallback = std::function<void()>;
  using MetadataSource = std::function<std::span<const WaylandOutputMetadata>()>;

  WaylandOutputs() = default;
  WaylandOutputs(const WaylandOutputs&) = delete;
  WaylandOutputs& operator=(const WaylandOutputs&) = delete;

  auto begin() const noexcept { return m_outputs.begin(); }
  auto end() const noexcept { return m_outputs.end(); }
  bool empty() const noexcept { return m_outputs.empty(); }
  std::size_t size() const noexcept { return m_outputs.size(); }
  const WaylandOutput& front() const noexcept { return m_outputs.front(); }
  const WaylandOutput& operator[](std::size_t index) const noexcept { return m_outputs[index]; }
  const WaylandOutput* find(const wl_output* output) const noexcept;

  // Runs when an output is ready, changed or removed.
  void setChangeCallback(ChangeCallback callback);
  // Installs an extension's live output metadata; pass {} to remove it. Entries apply to the output with the same
  // connector name when that output reports its name and on applyMetadata().
  void setMetadataSource(MetadataSource source);
  // Applies the source's entries to matching outputs, recomputing their configured scale, and fires the change
  // callback once if anything changed.
  void applyMetadata();

  // The rest is driven by WaylandConnection.
  void bindGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version);
  void removeGlobal(std::uint32_t name);
  // Destroys every protocol object without firing the change callback.
  void release();
  bool hasXdgOutputManager() const noexcept { return m_xdgOutputManager != nullptr; }
  void logSummary() const;

private:
  struct Events;

  WaylandOutput* findMutable(const wl_output* output) noexcept;
  WaylandOutput* findByXdg(const zxdg_output_v1* xdgOutput) noexcept;
  void notifyChanged() const;

  zxdg_output_manager_v1* m_xdgOutputManager = nullptr;
  std::vector<WaylandOutput> m_outputs;
  ChangeCallback m_changeCallback;
  MetadataSource m_metadataSource;
};
