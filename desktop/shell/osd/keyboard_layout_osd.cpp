#include "shell/osd/keyboard_layout_osd.h"

#include "config/config_types.h"
#include "dbus/tray/tray_service.h"
#include "shell/keyboard_layout_label.h"
#include "shell/osd/osd_overlay.h"
#include "umbriel/desktop_state.h"

#include <string>
#include <utility>

namespace {

  OsdContent makeKeyboardLayoutContent(std::string value) {
    return OsdContent{
        .kind = OsdKind::KeyboardLayout,
        .icon = "keyboard",
        .value = std::move(value),
        .showProgress = false,
    };
  }

  OsdContent makeLayoutContent(const std::string& layoutName, const Config& config) {
    return makeKeyboardLayoutContent(resolveKeyboardLayoutLabel(
        layoutName, KeyboardLayoutDisplayMode::Short, config.shell.keyboardLayout.customLabels
    ));
  }

  OsdContent makeInputMethodContent(const FcitxInputMethodState& state, const Config& config) {
    return makeKeyboardLayoutContent(
        resolveInputMethodLabel(state.label, KeyboardLayoutDisplayMode::Short, config.shell.keyboardLayout.customLabels)
    );
  }

} // namespace

void KeyboardLayoutOsd::bindOverlay(OsdOverlay& overlay) { m_overlay = &overlay; }

void KeyboardLayoutOsd::onLayoutChanged(const umbriel::DesktopState& platform, const Config& config) {
  const auto& layout = platform.keyboardLayout();
  if (!layout) {
    m_lastLayoutName.clear();
    return;
  }
  const auto& layoutName = layout->currentName();
  if (m_lastLayoutName.empty()) {
    m_lastLayoutName = layoutName;
    return;
  }
  if (layoutName == m_lastLayoutName) {
    return;
  }

  m_lastLayoutName = layoutName;
  if (m_inputMethodTracker.available()) {
    return;
  }
  if (m_overlay == nullptr) {
    return;
  }

  m_overlay->show(makeLayoutContent(layoutName, config));
}

void KeyboardLayoutOsd::onTrayChanged(const TrayService& tray, const Config& config, bool enabled) {
  const auto changed = m_inputMethodTracker.update(tray.items());
  if (!changed.has_value()) {
    return;
  }

  if (!enabled || m_overlay == nullptr) {
    return;
  }

  m_overlay->show(makeInputMethodContent(*changed, config));
}
