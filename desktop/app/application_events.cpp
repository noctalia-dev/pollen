#include "application.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "icons/icon_resolver.h"
#include "render/backend/render_backend.h"
#include "render/codecs/icon_color_scheme.h"
#include "ui/palette.h"

#include <algorithm>
#include <chrono>
#include <exception>

namespace {
  constexpr Logger kLog("app");

  // A reset that outlives this many retries is not a transient GPU hiccup. Back off between
  // attempts so a dead GPU does not spin the loop, and give up rather than retry forever.
  constexpr int kMaxGraphicsRecoveryAttempts = 8;
  constexpr std::chrono::milliseconds kGraphicsRecoveryBaseDelay{250};
  constexpr std::chrono::milliseconds kGraphicsRecoveryMaxDelay{5000};
} // namespace

void Application::onIconThemeChanged() {
  kLog.info("system icons changed; refreshing icon consumers");
  updateIconColorScheme();
  refreshIconConsumers();
}

void Application::refreshIconConsumers() {
  m_desktopIcons.requestLayout();
  m_bar.reload();
  m_panelManager.onIconThemeChanged();
  m_notificationToast.requestLayout();
}

bool Application::updateIconColorScheme() {
  auto roots = IconResolver::colorSchemeThemeRoots();
  if (roots == m_iconColorSchemeRoots && (roots.empty() || palette == m_iconColorSchemePalette)) {
    return false;
  }
  codecs::setIconColorScheme(roots, palette);
  m_iconColorSchemeRoots = std::move(roots);
  m_iconColorSchemePalette = palette;
  m_asyncTextureCache.reloadResidentTextures();
  return true;
}

void Application::onGraphicsReset(RenderGraphicsResetStatus status) {
  (void)status;
  if (m_graphicsRecoveryScheduled) {
    return;
  }
  m_graphicsRecoveryScheduled = true;
  DeferredCall::callLater([this] { recoverGraphicsAfterReset(); });
}

void Application::recoverGraphicsAfterReset() {
  m_graphicsRecoveryScheduled = false;
  try {
    // A robust-context reset invalidates the whole share group. Tear down every
    // child before replacing the root, and do it outside the render callback.
    m_thumbnailService.abandonGpuResources();
    m_sharedTextureCache.abandonGpuResources();
    m_asyncTextureCache.abandonGpuResources();
    m_renderContext.prepareForGraphicsReset();

    m_glShared.recreateRootContext();
    m_renderContext.restoreAfterGraphicsReset(m_glShared);

    m_sharedTextureCache.reloadResidentTextures();
    m_asyncTextureCache.reloadResidentTextures();
    m_renderContext.finishGraphicsResetRecovery();
    m_thumbnailService.invalidateGpuResources(m_renderContext.backend().textureManager());
    m_wallpaper.onGpuResourcesInvalidated();
    m_trayMenu.requestLayout();
    m_screenFrame.requestRedraw();
    m_screenCorners.requestRedraw();
    requestAllSurfacesRedraw();
    m_graphicsRecoveryAttempts = 0;
    kLog.info("graphics context recovery completed");
  } catch (const std::exception& e) {
    ++m_graphicsRecoveryAttempts;
    if (m_graphicsRecoveryAttempts >= kMaxGraphicsRecoveryAttempts) {
      kLog.error(
          "graphics context recovery failed after {} attempts; rendering stays disabled: {}",
          m_graphicsRecoveryAttempts, e.what()
      );
      return;
    }

    const auto delay =
        std::min(kGraphicsRecoveryBaseDelay * (1 << (m_graphicsRecoveryAttempts - 1)), kGraphicsRecoveryMaxDelay);
    kLog.warn(
        "graphics context recovery failed (attempt {}); retrying in {}ms: {}", m_graphicsRecoveryAttempts,
        delay.count(), e.what()
    );
    m_graphicsRecoveryScheduled = true;
    m_graphicsRecoveryTimer.start(delay, [this] { recoverGraphicsAfterReset(); });
  }
}

void Application::requestAllSurfacesRedraw() {
  DeferredCall::callLater([this] {
    m_bar.requestRedraw();
    m_desktopIcons.requestRedraw();
    m_desktopWidgetsController.requestRedraw();
    m_panelManager.requestRedraw();
    m_notificationToast.requestRedraw();
    m_osdOverlay.requestRedraw();
    m_colorPickerDialogPopup.requestRedraw();
    m_glyphPickerDialogPopup.requestRedraw();
  });
}
