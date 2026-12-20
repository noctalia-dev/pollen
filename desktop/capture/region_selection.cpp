#include "capture/region_selection.h"

#include "capture/screenshot_compose.h"
#include "capture/screenshot_state.h"
#include "config/config_service.h"
#include "core/input/key_modifiers.h"

namespace {

  std::uint32_t regionModifierMask(ScreenshotRegionModifier modifier) {
    switch (modifier) {
    case ScreenshotRegionModifier::Super:
      return KeyMod::Super;
    case ScreenshotRegionModifier::Ctrl:
      return KeyMod::Ctrl;
    case ScreenshotRegionModifier::Alt:
      return KeyMod::Alt;
    case ScreenshotRegionModifier::Shift:
      return KeyMod::Shift;
    case ScreenshotRegionModifier::Space:
    case ScreenshotRegionModifier::None:
      return 0;
    }
    return 0;
  }

} // namespace

namespace capture {

  RegionSelection::RegionSelection(WaylandConnection& wayland, ConfigService& configService, Hooks hooks)
      : m_wayland(wayland), m_configService(configService), m_hooks(std::move(hooks)) {}

  RegionSelection::~RegionSelection() = default;

  void RegionSelection::begin(
      RenderContext& renderContext, const ScreenshotOutputOptions& options, bool fullscreenPick,
      std::vector<FrozenScreenshot> frozen
  ) {
    m_options = options;
    m_fullscreenPick = fullscreenPick;
    ensure(renderContext);
    const bool isFrozen = !frozen.empty();
    m_overlay->setFrozenScreenshots(std::move(frozen));
    std::optional<LogicalRect> initial;
    if (!fullscreenPick && options.rememberLastRegion) {
      initial = loadRememberedRegion(m_configService);
      if (initial.has_value() && intersectGlobalRegion(m_wayland, *initial).empty()) {
        initial.reset();
      }
    }
    m_overlay->begin(isFrozen, fullscreenPick, !fullscreenPick && options.confirmRegion, initial);
  }

  void RegionSelection::cancel() {
    if (m_overlay != nullptr && m_overlay->isActive()) {
      m_overlay->cancelSelection();
    }
  }

  std::optional<std::vector<FrozenScreenshot>> RegionSelection::takeFrozen(const ScreenshotOutputOptions& options) {
    if (!options.freezeScreen || m_overlay == nullptr) {
      return std::nullopt;
    }
    return m_overlay->takeFrozenScreenshots();
  }

  void RegionSelection::ensure(RenderContext& renderContext) {
    if (m_overlay == nullptr) {
      m_overlay = std::make_unique<ScreenshotRegionOverlay>();
    }
    m_overlay->initialize(m_wayland, &renderContext);
    const auto& keybinds = m_configService.config().keybinds;
    m_overlay->setConfirmKeybindLabels(
        primaryKeybindLabel(keybinds.copy, KeybindAction::Copy),
        primaryKeybindLabel(keybinds.save, KeybindAction::Save),
        primaryKeybindLabel(keybinds.cancel, KeybindAction::Cancel)
    );
    const auto& screenshotCfg = m_configService.config().shell.screenshot;
    m_overlay->setRegionModifier(
        regionModifierMask(screenshotCfg.regionModifier),
        screenshotCfg.regionModifier == ScreenshotRegionModifier::Space
    );
    m_overlay->setSelectionBorderWidth(screenshotCfg.regionBorderWidth);
    m_overlay->setDimOpacity(screenshotCfg.regionDimOpacity);
    m_overlay->setShowRegionHint(screenshotCfg.showRegionHint);
    m_overlay->setShowRegionDimensions(screenshotCfg.showRegionDimensions);
    m_overlay->setFailureCallback([this](const std::string& message) {
      m_fullscreenPick = false;
      m_hooks.failed(message);
    });

    m_overlay->setCompleteCallback([this](std::optional<LogicalRect> region, wl_output* output, ConfirmAction action) {
      onComplete(region, output, action);
    });
  }

  void RegionSelection::onComplete(std::optional<LogicalRect> region, wl_output* output, ConfirmAction action) {
    if (!region.has_value()) {
      if (auto abandoned = m_overlay->takeAbandonedRegion(); abandoned.has_value() && m_options.rememberLastRegion) {
        rememberRegion(m_configService, *abandoned);
      }
      m_overlay->setFrozenScreenshots({});
      m_fullscreenPick = false;
      m_hooks.cancelled();
      return;
    }

    if (m_fullscreenPick) {
      m_fullscreenPick = false;
      if (output == nullptr) {
        m_overlay->setFrozenScreenshots({});
        m_hooks.cancelled();
        return;
      }
      m_hooks.outputPicked(output, m_options, takeFrozen(m_options));
      return;
    }

    if (m_options.rememberLastRegion) {
      rememberRegion(m_configService, *region);
    }

    ScreenshotOutputOptions options = m_options;
    if (action != ConfirmAction::None && options.skipAnnotateOnCopySave) {
      options.annotate = false;
    }
    if (action == ConfirmAction::ForceClipboard) {
      options.copyToClipboard = true;
      options.saveToFile = false;
    } else if (action == ConfirmAction::ForceSave) {
      options.copyToClipboard = false;
      options.saveToFile = true;
    }
    m_hooks.regionPicked(*region, options, takeFrozen(options));
  }

} // namespace capture
