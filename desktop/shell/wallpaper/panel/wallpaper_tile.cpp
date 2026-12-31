#include "shell/wallpaper/panel/wallpaper_tile.h"

#include "render/animation/animation_manager.h"
#include "render/codecs/thumbnail_service.h"
#include "render/core/renderer.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <utility>

WallpaperTile::WallpaperTile(float cellWidth, float cellHeight, float contentScale)
    : m_cellWidth(cellWidth), m_cellHeight(cellHeight), m_contentScale(contentScale) {
  auto layout = ui::column({
      .out = &m_layout,
      .align = FlexAlign::Center,
      .padding = Style::spaceXs * m_contentScale,
      .styleRadius = Style::radiusXl + Style::spaceXs,
      .styleRadiusScale = m_contentScale,
  });
  addChild(std::move(layout));

  m_layout->addChild(
      ui::box({
          .out = &m_thumbHost,
          .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
          .styleRadius = Style::radiusXl,
          .styleRadiusScale = m_contentScale,
      })
  );

  m_thumbHost->addChild(
      ui::image({
          .out = &m_thumb,
          .fit = ImageFit::Cover,
          .styleRadius = Style::radiusXl,
          .styleRadiusScale = m_contentScale,
          .participatesInLayout = false,
      })
  );

  m_thumbHost->addChild(
      ui::glyph({
          .out = &m_folderGlyph,
          .glyph = "folder",
          .glyphSize = Style::controlHeightSm * m_contentScale,
          .color = colorSpecFromRole(ColorRole::Primary),
          .visible = false,
          .participatesInLayout = false,
      })
  );

  m_thumbHost->addChild(
      ui::glyph({
          .out = &m_loadingGlyph,
          .glyph = "hourglass-empty",
          .color = colorSpecFromRole(ColorRole::OnSurface, 0.5F),
          .visible = false,
          .participatesInLayout = false,
      })
  );

  const float checkSize = (Style::baseGlyphSize + 2 * Style::spaceXs) * m_contentScale;
  m_thumbHost->addChild(
      ui::column(
          {.out = &m_check,
           .align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .fill = colorSpecFromRole(ColorRole::Primary),
           .styleRadius = checkSize * 0.5F,
           .width = checkSize,
           .height = checkSize,
           .visible = false,
           .participatesInLayout = false},
          ui::glyph(
              {.glyph = "check",
               .glyphSize = Style::baseGlyphSize * m_contentScale,
               .color = colorSpecFromRole(ColorRole::OnPrimary)}
          )
      )
  );
  m_thumbHost->addChild(
      ui::label({
          .out = &m_label,
          .font = {.size = Style::fontSizeCaption * m_contentScale, .weight = FontWeight::Medium},
          .maxLines = 1,
          .visible = false,
          .participatesInLayout = false,
      })
  );

  setCellSize(cellWidth, cellHeight);
}

WallpaperTile::~WallpaperTile() { releaseThumbnail(); }

void WallpaperTile::setThumbnailService(ThumbnailService* service) {
  if (m_thumbnails == service) {
    return;
  }
  releaseThumbnail();
  m_thumbnails = service;
  if (m_hasEntry && !m_entry.isDir && m_thumbnails != nullptr) {
    m_thumbPath = m_entry.absPath.string();
    // Acquisition is deferred to refreshThumbnail once the display size is known.
  }
}

void WallpaperTile::layoutThumbOverlays() {
  if (m_thumbHost == nullptr || m_thumbFrameWidth <= 0.0F || m_thumbFrameHeight <= 0.0F) {
    return;
  }

  const float w = m_thumbFrameWidth;
  const float h = m_thumbFrameHeight;
  const float inset = Style::spaceSm * m_contentScale;
  const float checkY = h - m_check->height() - inset;
  m_check->setPosition(Style::rtl() ? inset : w - m_check->width() - inset, checkY);
  m_thumb->setPosition(0.0F, 0.0F);
  m_thumb->setFrameSize(w, h);

  if (m_folderGlyph->visible()) {
    const float gap = Style::spaceXs * m_contentScale;
    const float top = (h - m_folderGlyph->height() - gap - m_label->height()) * 0.5F;
    m_folderGlyph->setPosition((w - m_folderGlyph->width()) * 0.5F, top);
    m_label->setPosition((w - m_label->width()) * 0.5F, top + m_folderGlyph->height() + gap);
  } else if (m_label->visible()) {
    m_label->setPosition(
        Style::rtl() ? w - m_label->width() - inset : inset, checkY + (m_check->height() - m_label->height()) * 0.5F
    );
  }

  if (m_loadingGlyph != nullptr) {
    const float loadingSize = m_loadingGlyph->width() > 0.0F ? m_loadingGlyph->width() : std::min(w, h) * 0.32F;
    m_loadingGlyph->setPosition(std::round((w - loadingSize) * 0.5F), std::round((h - loadingSize) * 0.5F));
  }
}

void WallpaperTile::setCellSize(float cellWidth, float cellHeight) {
  m_cellWidth = cellWidth;
  m_cellHeight = cellHeight;
  setSize(cellWidth, cellHeight);

  const float padding = Style::spaceXs * m_contentScale;
  m_thumbFrameWidth = std::max(0.0F, cellWidth - padding * 2.0F);
  m_thumbFrameHeight = std::max(0.0F, cellHeight - padding * 2.0F);
  m_layout->setFrameSize(cellWidth, cellHeight);
  m_thumbHost->setFrameSize(m_thumbFrameWidth, m_thumbFrameHeight);
  m_loadingGlyph->setGlyphSize(std::min(m_thumbFrameWidth, m_thumbFrameHeight) * 0.32F);
}

void WallpaperTile::doLayout(Renderer& renderer) {
  Node::doLayout(renderer);
  if (m_check->visible()) {
    m_check->layout(renderer);
  }
  if (m_folderGlyph->visible()) {
    m_folderGlyph->measure(renderer);
  }
  if (m_label->visible()) {
    const float inset = Style::spaceSm * m_contentScale;
    const float reserved = m_check->visible() ? m_check->width() + inset : 0.0F;
    m_label->setMaxWidth(std::max(1.0F, m_thumbFrameWidth - 2 * inset - reserved));
    m_label->measure(renderer);
  }
  layoutThumbOverlays();
}

void WallpaperTile::setEntry(const WallpaperEntry& entry, Renderer& renderer, bool parentTile) {
  if (entry.isDir) {
    m_folderGlyph->setGlyph(parentTile ? (Style::rtl() ? "corner-up-right" : "corner-up-left") : "folder");
  }
  const bool sameEntry =
      m_hasEntry && m_entry.absPath == entry.absPath && m_entry.name == entry.name && m_entry.isDir == entry.isDir;
  if (sameEntry) {
    setVisible(true);
    refreshThumbnail(renderer);
    return;
  }

  if (auto* animations = animationManager(); animations && m_scaleAnimId) {
    animations->cancel(m_scaleAnimId);
  }
  m_scaleAnimId = 0;
  m_targetScale = 1.0F;
  m_thumb->setScale(1.0F);
  releaseThumbnail();
  m_entry = entry;
  m_hasEntry = true;
  setVisible(true);
  m_folderGlyph->setVisible(entry.isDir);
  m_loadingGlyph->setVisible(false);
  if (entry.isDir) {
    m_label->setText(entry.name);
    m_thumb->clear(renderer);
    m_thumb->setVisible(false);
  } else {
    m_thumbPath = entry.absPath.string();
    refreshThumbnail(renderer);
  }
}

void WallpaperTile::refreshThumbnail(Renderer& renderer) {
  if (!m_hasEntry || m_entry.isDir || m_thumb == nullptr) {
    return;
  }
  if (m_thumbnails == nullptr || m_thumbPath.empty()) {
    m_thumb->clear(renderer);
    return;
  }

  // Decode the thumbnail at the tile's physical display size so it stays crisp
  // under ui_scale / fractional scaling instead of upscaling the 192px default.
  const int targetPx = thumbnailTargetPx(renderer);
  if (targetPx > 0 && targetPx != m_thumbTargetPx) {
    if (m_thumbTargetPx > 0) {
      m_thumbnails->release(m_thumbPath, m_thumbTargetPx);
    }
    m_thumbnails->acquire(m_thumbPath, targetPx);
    m_thumbTargetPx = targetPx;
  }
  if (m_thumbTargetPx <= 0) {
    m_thumb->clear(renderer);
    return;
  }

  const TextureHandle handle = m_thumbnails->peek(m_thumbPath, m_thumbTargetPx);
  if (handle.id != 0) {
    m_thumb->setExternalTexture(renderer, handle);
    m_thumb->setVisible(true);
    if (m_loadingGlyph != nullptr) {
      m_loadingGlyph->setVisible(false);
    }
  } else {
    m_thumb->clear(renderer);
    m_thumb->setVisible(false);
    if (m_loadingGlyph != nullptr) {
      m_loadingGlyph->setVisible(true);
    }
  }
}

void WallpaperTile::releaseThumbnail() {
  if (!m_thumbPath.empty() && m_thumbnails != nullptr && m_thumbTargetPx > 0) {
    m_thumbnails->release(m_thumbPath, m_thumbTargetPx);
  }
  m_thumbPath.clear();
  m_thumbTargetPx = 0;
}

int WallpaperTile::thumbnailTargetPx(const Renderer& renderer) const {
  const float scale = std::max(1.0F, renderer.renderScale());
  const float basis = std::max(m_cellWidth, m_cellHeight);
  if (basis <= 0.0F) {
    return 0;
  }
  return static_cast<int>(std::lround(basis * scale));
}

void WallpaperTile::setPhotoScale(float scale) {
  if (scale == m_targetScale) {
    return;
  }
  m_targetScale = scale;
  if (auto* animations = animationManager()) {
    if (m_scaleAnimId) {
      if (animations->retargetSpring(m_scaleAnimId, scale)) {
        return;
      }
      animations->cancel(m_scaleAnimId);
    }
    m_scaleAnimId = animations->animateSpring(
        {m_thumb->scale()}, scale, kControlSpring, [thumb = m_thumb](float value) { thumb->setScale(value); },
        [this] { m_scaleAnimId = 0; }, m_thumb
    );
  } else {
    m_scaleAnimId = 0;
    m_thumb->setScale(scale);
  }
}

void WallpaperTile::setItemState(ItemState state) {
  constexpr ImageScrim fade{
      .direction = GradientDirection::Vertical,
      .stops = {{{0, {0, 0, 0, 0}}, {0.60F, {0, 0, 0, 0}}, {0.85F, {0, 0, 0, 0.62F}}, {1, {0, 0, 0, 0.80F}}}},
      .enabled = true,
  };
  const bool ready = !m_entry.isDir && m_thumb->hasImage();
  const bool caption = state.chosen && ready;
  m_label->setVisible(m_entry.isDir || caption);
  if (caption) {
    m_label->setText(m_entry.absPath.stem().string());
    m_label->setColor(Color{1, 1, 1, 1});
  }
  m_thumb->setScrim(caption ? fade : ImageScrim{});
  m_thumbHost->setFill(caption ? fixedColorSpec({0, 0, 0, 1}) : colorSpecFromRole(ColorRole::SurfaceContainer));

  // Keep the lift inside the padding so the keyboard ring stays visible.
  const float extent = std::max(m_thumbFrameWidth, m_thumbFrameHeight);
  const float room = 2 * (Style::spaceXs - Style::focusRingWidth) * m_contentScale;
  const bool lift = ready && (state.hovered || state.target) && !state.pressed;
  setPhotoScale(lift && extent > 0 ? 1.0F + std::min(0.02F, room / extent) : 1.0F);

  // The check marks the current wallpaper; a chosen fill would frame the thumbnail twice.
  m_check->setVisible(state.chosen);
  state.chosen = false;
  const ItemPart parts[] = {{m_label, ColorRole::OnSurfaceVariant}, {m_folderGlyph, ColorRole::Primary}};
  applyItemState(*m_layout, state, std::span{parts}.first(m_entry.isDir ? 2 : 0), {.scale = m_contentScale});
}
