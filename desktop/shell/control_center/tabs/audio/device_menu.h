#pragma once

#include "ui/controls/context_menu.h"
#include "ui/controls/context_menu_popup.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

class Node;
class RenderContext;
class WaylandConnection;
struct AudioNode;

// PipeWire sink/source descriptions are "card + profile/port" concatenations, so a multi-port card
// yields several near-identical labels. Labels sharing a substantial token prefix are folded under one
// non-interactive header so each entry carries only its distinguishing tail.
std::vector<ContextMenuControlEntry>
audioDeviceEntries(std::span<const AudioNode> devices, std::uint32_t defaultId, std::optional<std::uint32_t> checkedId);

// The device list popup of the audio view. One popup serves the default devices and the application routes.
class AudioDeviceMenu {
public:
  AudioDeviceMenu(WaylandConnection& wayland, RenderContext& renderContext);

  void open(
      const Node& anchor, float scale, std::vector<ContextMenuControlEntry> entries,
      std::function<void(std::uint32_t)> activate
  );
  // Also drops an activation still pending from a menu that has just closed.
  void close() { m_popup.close(); }
  // Returns false when no menu is open.
  bool dismiss();

private:
  ContextMenuPopup m_popup;
};
