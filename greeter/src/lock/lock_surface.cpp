#include "lock/lock_surface.h"

#include "appearance.h"
#include "ext-session-lock-v1-client-protocol.h"
#include "render/backend/render_backend.h"
#include "render/core/damage_region.h"
#include "render/core/texture_manager.h"
#include "render/render_context.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <wayland-client.h>

namespace greeter {
  LockSurface::LockSurface(WaylandConnection& connection, ext_session_lock_v1* lock, const WaylandOutput& output)
      : Surface(connection), m_lock(lock), m_output(output.output) {
    updateOutputScale(output.scale, static_cast<std::uint32_t>(output.configuredScaleNumerator));
    m_background = ui::box({.fill = colorSpecFromRole(ColorRole::Surface)});
    m_background->addChild(ui::image({.out = &m_image, .fit = ImageFit::Cover}));
    m_image->setAsyncReadyCallback([this] {
      m_backdropDirty = true;
      requestLayout();
      requestRedraw();
    });
    m_background->addChild(ui::image({.out = &m_backdrop, .fit = ImageFit::Stretch}));
    m_backdrop->setStyleRadius(Style::radiusXl);
    m_backdrop->setVisible(false);
    m_background->addChild(
        ui::scrollView({
            .out = &m_card,
            .viewportPaddingH = Style::spaceLg,
            .viewportPaddingV = Style::spaceLg,
            .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
            .styleRadius = Style::radiusXl,
        })
    );
    m_card->content()->setAlign(FlexAlign::Stretch);
    setSceneRoot(m_background.get());
    setHoldFirstFrameForPendingContent(false);
    setPrepareFrameCallback([this](bool, bool) { layout(); });
  }

  LockSurface::~LockSurface() {
    m_connection.unregisterSurface(wlSurface());
    if (m_role) {
      ext_session_lock_surface_v1_destroy(m_role);
    }
  }

  bool LockSurface::initialize() {
    if (!createWlSurface()) {
      return false;
    }
    m_connection.registerSurfaceOutput(wlSurface(), m_output);
    m_role = ext_session_lock_v1_get_lock_surface(m_lock, wlSurface(), m_output);
    static constexpr ext_session_lock_surface_v1_listener listener{
        .configure = [](void* data, ext_session_lock_surface_v1* role, std::uint32_t serial, std::uint32_t width,
                        std::uint32_t height) {
          auto& surface = *static_cast<LockSurface*>(data);
          ext_session_lock_surface_v1_ack_configure(role, serial);
          surface.discardPendingFrameCallback();
          surface.onConfigure(width, height);
          surface.requestLayout();
        },
    };
    if (!m_role || ext_session_lock_surface_v1_add_listener(m_role, &listener, this) != 0) {
      return false;
    }
    // Unlike an xdg role, the compositor sends configure without a first (null) commit.
    setOpaque(true);
    setRunning(true);
    return true;
  }

  void LockSurface::updateOutput(
      const WaylandOutput& output, const Wallpaper& wallpaper, pollen::desktop::ipc::appearance::Panel panel
  ) {
    m_backdropDirty |= m_panel != panel;
    m_panel = panel;
    m_card->setFill(scaleAlpha(colorSpecFromRole(ColorRole::SurfaceContainer), panel.opacity));
    updateOutputScale(output.scale, static_cast<std::uint32_t>(output.configuredScaleNumerator));
    m_background->setFill(wallpaper.color ? fixedColorSpec(*wallpaper.color) : colorSpecFromRole(ColorRole::Surface));
    if (m_imagePath != wallpaper.image || m_pixels != wallpaper.pixels) {
      m_imagePath = wallpaper.image;
      m_pixels = wallpaper.pixels;
      m_backgroundChanged = true;
    }
    wake();
  }

  void LockSurface::wake() {
    discardPendingFrameCallback();
    renderTarget().damageState().invalidateAll();
    requestLayout();
    requestRedraw();
  }

  void LockSurface::resumeIfStalled() {
    // An output switched off during a swap may never deliver the old frame callback.
    if (m_frameStarted != std::chrono::steady_clock::time_point{}
        && std::chrono::steady_clock::now() - m_frameStarted > std::chrono::seconds(1)) {
      m_frameStarted = {};
      wake();
    }
  }

  void LockSurface::render() {
    m_frameStarted = std::chrono::steady_clock::now();
    Surface::render();
    if (!hasPresentedFrame() || !renderTarget().isReady() || renderTarget().damageState().forceFullDamage()) {
      throw std::runtime_error("Cannot present lock surface");
    }
  }

  void LockSurface::layout() {
    if (!renderContext()->makeCurrent(renderTarget())) {
      throw std::runtime_error("Cannot draw lock surface");
    }
    auto& renderer = renderTarget().renderer();
    const auto w = static_cast<float>(width());
    const auto h = static_cast<float>(height());
    const bool resized = m_background->width() != w || m_background->height() != h;
    m_background->setSize(w, h);
    m_image->setSize(w, h);
    if (m_backgroundChanged) {
      m_backgroundChanged = false;
      m_backdropDirty = true;
      if (m_pixels) {
        gsize size = 0;
        const auto* rgba = static_cast<const std::uint8_t*>(g_bytes_get_data(m_pixels->rgba.get(), &size));
        m_image->setSourceRaw(
            renderer, rgba, size, m_pixels->width, m_pixels->height, 4 * m_pixels->width, PixmapFormat::RGBA
        );
      } else if (!m_imagePath.empty()) {
        m_image->setSourceFile(renderer, m_imagePath);
      } else {
        m_image->clear(renderer);
      }
    }
    m_image->layout(renderer);

    const float scale = std::max(1.F, renderContext()->textScale());
    const float available = std::max(1.F, w - 2 * Style::spaceLg);
    const float cardWidth = std::min(available, std::round(384.F * scale));
    LayoutConstraints bounds;
    bounds.setExactWidth(cardWidth);
    bounds.setMaxHeight(std::max(1.F, h - Style::spaceLg));
    const auto size = m_card->measure(renderer, bounds);
    m_card->arrange(
        renderer, {std::floor((w - size.width) / 2), std::floor((h - size.height) / 2), size.width, size.height}
    );
    try {
      layoutBackdrop(resized);
    } catch (const std::runtime_error&) {
      // A driver that cannot compile the optional blur shader must still show the prompt.
      renderContext()->backend().bindDefaultFramebuffer();
      m_panel.blur = false;
      m_backdrop->setVisible(false);
    }
  }

  void LockSurface::layoutBackdrop(bool resized) {
    // The lock surface stays opaque. Only sample our own wallpaper, never a compositor capture.
    auto& renderer = renderTarget().renderer();
    const float width = m_card->width(), height = m_card->height();
    if (!m_panel.blur || m_panel.opacity >= 1.0F || m_image->textureId() == TextureId{} || width <= 0 || height <= 0) {
      if (m_blurred) {
        m_backdrop->setVisible(false);
        m_backdrop->clear(renderer);
        m_blurred.reset();
      }
      return;
    }
    const float x = m_card->x(), y = m_card->y();
    if (!m_backdropDirty
        && !resized
        && m_blurred
        && m_backdrop->x() == x
        && m_backdrop->y() == y
        && m_backdrop->width() == width
        && m_backdrop->height() == height) {
      return;
    }
    // Render just the card crop at half resolution. Typing reuses the result.
    auto& backend = renderContext()->backend();
    const auto w = static_cast<std::uint32_t>(std::ceil(width / 2));
    const auto h = static_cast<std::uint32_t>(std::ceil(height / 2));
    auto target = backend.createFramebuffer(w, h);
    auto scratch = backend.createFramebuffer(w, h);
    if (!target || !target->valid() || !scratch || !scratch->valid()) {
      backend.bindDefaultFramebuffer();
      m_panel.blur = false;
      m_backdrop->setVisible(false);
      return;
    }
    backend.disableScissor();
    backend.bindFramebuffer(*target);
    backend.setViewport(w, h);
    backend.setBlendMode(RenderBlendMode::Disabled);
    backend.clear(rgba(0.0F, 0.0F, 0.0F, 0.0F));
    backend.drawImage(
        RenderImageDraw{
            .texture = m_image->textureId(),
            .surfaceWidth = width,
            .surfaceHeight = height,
            .width = m_image->width(),
            .height = m_image->height(),
            .fitMode = RenderImageFitMode::Cover,
            .textureWidth = static_cast<float>(m_image->sourceWidth()),
            .textureHeight = static_cast<float>(m_image->sourceHeight()),
            .transform = Mat3::translation(-x, height + y) * Mat3::scale(1.0F, -1.0F),
        }
    );
    constexpr float radius = 16.0F;
    backend.bindFramebuffer(*scratch);
    backend.drawFramebufferBlur(target->colorTexture(), w, h, 1, 0, radius);
    backend.bindFramebuffer(*target);
    backend.drawFramebufferBlur(scratch->colorTexture(), w, h, 0, 1, radius);
    backend.bindDefaultFramebuffer();

    m_backdrop->setExternalTexture(renderer, {target->colorTexture(), static_cast<int>(w), static_cast<int>(h)});
    m_blurred = std::move(target);
    m_backdrop->setPosition(x, y);
    m_backdrop->setSize(width, height);
    m_backdrop->setVisible(true);
    m_backdrop->layout(renderer);
    m_backdropDirty = false;
  }
} // namespace greeter
