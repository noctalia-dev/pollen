#include "shell/control_center/tabs/audio/device_menu.h"

#include "pipewire/pipewire_service.h"
#include "render/scene/node.h"
#include "shell/panel/panel_manager.h"
#include "shell/tooltip/tooltip_manager.h"
#include "ui/style.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

namespace {

  std::vector<std::string_view> deviceLabelTokens(std::string_view label) {
    std::vector<std::string_view> tokens;
    std::size_t pos = 0;
    while (pos < label.size()) {
      while (pos < label.size() && label[pos] == ' ') {
        ++pos;
      }
      const std::size_t start = pos;
      while (pos < label.size() && label[pos] != ' ') {
        ++pos;
      }
      if (pos > start) {
        tokens.push_back(label.substr(start, pos - start));
      }
    }
    return tokens;
  }

  std::size_t commonTokenCount(std::span<const std::string_view> a, std::span<const std::string_view> b) {
    const std::size_t limit = std::min(a.size(), b.size());
    std::size_t count = 0;
    while (count < limit && a[count] == b[count]) {
      ++count;
    }
    return count;
  }

  std::string joinTokens(std::span<const std::string_view> tokens) {
    std::string out;
    for (const std::string_view token : tokens) {
      if (!out.empty()) {
        out.push_back(' ');
      }
      out.append(token);
    }
    return out;
  }

  struct DeviceMenuItem {
    std::uint32_t id = 0;
    std::string label;
    bool selected = false;
  };

} // namespace

std::vector<ContextMenuControlEntry> audioDeviceEntries(
    std::span<const AudioNode> devices, std::uint32_t defaultId, std::optional<std::uint32_t> checkedId
) {
  constexpr std::size_t kMinSharedTokens = 2;

  // Hide devices whose active route is unavailable (e.g. an HDMI port with nothing plugged in), but
  // always keep the current default so the active selection is never hidden.
  std::vector<DeviceMenuItem> items;
  items.reserve(devices.size());
  for (const auto& device : devices) {
    if (device.available || device.id == defaultId) {
      items.push_back({.id = device.id, .label = audioDeviceLabel(device), .selected = device.id == checkedId});
    }
  }

  std::ranges::sort(items, [](const DeviceMenuItem& a, const DeviceMenuItem& b) {
    return std::tie(a.label, a.id) < std::tie(b.label, b.id);
  });

  std::vector<std::vector<std::string_view>> tokens;
  tokens.reserve(items.size());
  for (const DeviceMenuItem& item : items) {
    tokens.push_back(deviceLabelTokens(item.label));
  }

  auto deviceEntry = [](const DeviceMenuItem& item, std::string label, std::uint8_t indentLevel = 0) {
    return ContextMenuControlEntry{
        .id = static_cast<std::int32_t>(item.id),
        .label = std::move(label),
        .checkmark = true,
        .toggleState = item.selected ? 1 : 0,
        .indentLevel = indentLevel,
        .ellipsize = TextEllipsize::Middle,
    };
  };

  std::vector<ContextMenuControlEntry> entries;
  entries.reserve(items.size());
  std::size_t i = 0;
  while (i < items.size()) {
    // Grow the run while the shared token prefix stays substantial.
    std::size_t shared = tokens[i].size();
    std::size_t j = i + 1;
    while (j < items.size()) {
      const std::size_t common = commonTokenCount(std::span(tokens[i]).first(shared), tokens[j]);
      if (common < kMinSharedTokens) {
        break;
      }
      shared = common;
      ++j;
    }
    // A member whose whole label is the shared prefix would fold to an empty entry; keep such
    // runs unfolded (the first item is emitted alone and grouping restarts at the next one).
    bool foldable = j - i >= 2;
    for (std::size_t k = i; foldable && k < j; ++k) {
      foldable = tokens[k].size() > shared;
    }
    if (foldable) {
      entries.push_back({
          .label = joinTokens(std::span(tokens[i]).first(shared)),
          .header = true,
          .ellipsize = TextEllipsize::Middle,
      });
      for (std::size_t k = i; k < j; ++k) {
        entries.push_back(deviceEntry(items[k], joinTokens(std::span(tokens[k]).subspan(shared)), 1));
      }
      if (j < items.size()) {
        entries.push_back({.separator = true});
      }
      i = j;
    } else {
      entries.push_back(deviceEntry(items[i], items[i].label));
      ++i;
    }
  }
  return entries;
}

AudioDeviceMenu::AudioDeviceMenu(WaylandConnection& wayland, RenderContext& renderContext)
    : m_popup(wayland, renderContext) {}

void AudioDeviceMenu::open(
    const Node& anchor, float scale, std::vector<ContextMenuControlEntry> entries,
    std::function<void(std::uint32_t)> activate
) {
  auto& panels = PanelManager::instance();
  const auto parent = panels.fallbackPopupParentContext();
  if (!parent || entries.empty()) {
    return;
  }

  float x = 0.0F;
  float y = 0.0F;
  Node::absolutePosition(&anchor, x, y);
  TooltipManager::instance().forceDestroy();
  m_popup.setOnActivate([activate = std::move(activate)](const ContextMenuControlEntry& entry) {
    activate(static_cast<std::uint32_t>(std::max<std::int32_t>(0, entry.id)));
  });
  m_popup.setOnDismissed([surface = parent->surface] {
    // The panel manager may already be gone when the popup is destroyed at shutdown.
    if (auto* manager = PanelManager::current()) {
      manager->clearActivePopup();
      manager->endAttachedPopup(surface);
    }
  });
  m_popup.open({
      .entries = std::move(entries),
      .variant = ContextMenuVariant::Picker,
      .minMenuWidth = std::max(anchor.width(), Style::fontSizeBody * 17 * scale),
      .contentScale = scale,
      .maxVisible = 10,
      .anchor =
          {.x = static_cast<std::int32_t>(x),
           .y = static_cast<std::int32_t>(y),
           .width = static_cast<std::int32_t>(anchor.width()),
           .height = static_cast<std::int32_t>(anchor.height())},
      .parent = {.attach = parent->attach, .output = parent->output},
      .pointerParentSurface = parent->surface,
  });
  if (m_popup.isOpen()) {
    panels.beginAttachedPopup(parent->surface);
    panels.setActivePopup(&m_popup);
  }
}

bool AudioDeviceMenu::dismiss() {
  if (!m_popup.isOpen()) {
    return false;
  }
  m_popup.close();
  return true;
}
