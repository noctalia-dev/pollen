#include "shell/launcher/overview_search.h"

#include "core/input/key_modifiers.h"
#include "core/log.h"
#include "shell/panel/panel_manager.h"
#include "umbriel-overview-search-v1-client-protocol.h"

#include <utility>
#include <xkbcommon/xkbcommon.h>

namespace {
  constexpr Logger kLog("overview-search");
}

void OverviewSearch::onGlobal(
    wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t /*version*/
) {
  if (interface != umbriel_overview_search_v1_interface.name) {
    return;
  }
  static constexpr umbriel_overview_search_v1_listener listener{
      .unavailable =
          [](void* data, umbriel_overview_search_v1*) {
            kLog.warn("Umbriel overview search is already in use or access was denied");
            static_cast<OverviewSearch*>(data)->releaseGlobals();
          },
      .start =
          [](void* data, umbriel_overview_search_v1*, const char* text) {
            auto& self = *static_cast<OverviewSearch*>(data);
            self.m_pending.clear();
            if (self.m_panels) {
              self.m_panels->openPanel("launcher", {.context = text});
            }
          },
      .key =
          [](void* data, umbriel_overview_search_v1*, std::uint32_t sym, std::uint32_t shift) {
            auto& self = *static_cast<OverviewSearch*>(data);
            if (self.m_panels && self.m_panels->isOpenPanel("launcher")) {
              self.m_pending.push_back({
                  .sym = sym,
                  .utf32 = xkb_keysym_to_utf32(sym),
                  .modifiers = shift ? KeyMod::Shift : 0U,
                  .pressed = true,
              });
            }
          },
  };
  m_search = static_cast<umbriel_overview_search_v1*>(
      wl_registry_bind(registry, name, &umbriel_overview_search_v1_interface, 1)
  );
  umbriel_overview_search_v1_add_listener(m_search, &listener, this);
  if (m_panels) {
    umbriel_overview_search_v1_set_enabled(m_search, 1);
  }
}

void OverviewSearch::releaseGlobals() {
  if (m_search) {
    umbriel_overview_search_v1_destroy(m_search);
    m_search = nullptr;
  }
  m_pending.clear();
}

void OverviewSearch::setEnabled(bool enabled, PanelManager& panels) {
  if (enabled == (m_panels != nullptr)) {
    return;
  }
  m_panels = enabled ? &panels : nullptr;
  m_pending.clear();
  if (m_search) {
    umbriel_overview_search_v1_set_enabled(m_search, enabled);
  } else if (enabled) {
    kLog.warn("Type to launch requires Umbriel overview search support");
  }
}

void OverviewSearch::onKeyboardEnter() {
  // The panel creates its input on the first frame. Enter precedes normal keyboard events on this connection.
  for (const auto& event : std::exchange(m_pending, {})) {
    if (!m_panels->isOpenPanel("launcher") || !m_panels->onKeyboardEvent(event)) {
      break;
    }
  }
}
