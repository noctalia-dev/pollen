#include "shell/wallpaper/panel/wallpaper_tile.h"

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
  });
  addChild(std::move(layout));

  m_layout->addChild(
      ui::box({
          .out = &m_thumbHost,
          .styleRadius = Style::radiusLg,
          .styleRadiusScale = m_contentScale,
          .configure = [](Box& box) { box.setClipChildren(true); },
      })
  );

  m_thumbHost->addChild(
      ui::image({
          .out = &m_thumb,
          .fit = ImageFit::Cover,
          .styleRadius = Style::radiusLg,
          .styleRadiusScale = m_contentScale,
          .participatesInLayout = false,
      })
  );

  m_thumbHost->addChild(
      ui::glyph({
          .out = &m_folderGlyph,
          .glyph = "folder",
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
           .radius = checkSize * 0.5F,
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
  m_layout->addChild(
      ui::label({
          .out = &m_label,
          .fontSize = Style::fontSizeCaption * m_contentScale,
          .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          .maxLines = 1,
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
  m_check->setPosition(w - m_check->width() - inset, h - m_check->height() - inset);

  if (m_thumb != nullptr) {
    m_thumb->setPosition(0.0F, 0.0F);
    m_thumb->setFrameSize(w, h);
  }

  if (m_folderGlyph != nullptr) {
    const float folderSize = m_folderGlyph->width() > 0.0F ? m_folderGlyph->width() : std::min(w, h) * 0.45F;
    m_folderGlyph->setPosition(std::round((w - folderSize) * 0.5F), std::round((h - folderSize) * 0.5F));
  }

  if (m_loadingGlyph != nullptr) {
    const float loadingSize = m_loadingGlyph->width() > 0.0F ? m_loadingGlyph->width() : std::min(w, h) * 0.32F;
    m_loadingGlyph->setPosition(std::round((w - loadingSize) * 0.5F), std::round((h - loadingSize) * 0.5F));
  }
}

float WallpaperTile::captionHeight(float contentScale) noexcept {
  return Style::spaceXs * contentScale + Style::fontSizeCaption * contentScale * 1.4F;
}

void WallpaperTile::setShowName(bool showName) {
  if (m_showName == showName) {
    return;
  }
  m_showName = showName;
  if (m_label != nullptr) {
    m_label->setVisible(showName);
  }
  setCellSize(m_cellWidth, m_cellHeight);
}

void WallpaperTile::setCellSize(float cellWidth, float cellHeight) {
  m_cellWidth = cellWidth;
  m_cellHeight = cellHeight;
  setSize(cellWidth, cellHeight);

  const float padding = Style::spaceXs * m_contentScale;
  const float innerGap = Style::spaceXs * m_contentScale;
  const float captionH = m_showName ? captionHeight(m_contentScale) : 0.0F;
  m_thumbFrameWidth = std::max(0.0F, cellWidth - padding * 2.0F);
  m_thumbFrameHeight = std::max(0.0F, cellHeight - padding * 2.0F - captionH);

  if (m_layout != nullptr) {
    m_layout->setGap(m_showName ? innerGap : 0.0F);
    m_layout->setPadding(padding);
    m_layout->setFrameSize(cellWidth, cellHeight);
  }
  if (m_thumbHost != nullptr) {
    m_thumbHost->setFrameSize(m_thumbFrameWidth, m_thumbFrameHeight);
  }
  if (m_folderGlyph != nullptr) {
    m_folderGlyph->setGlyphSize(std::min(m_thumbFrameWidth, m_thumbFrameHeight) * 0.45F);
  }
  if (m_loadingGlyph != nullptr) {
    m_loadingGlyph->setGlyphSize(std::min(m_thumbFrameWidth, m_thumbFrameHeight) * 0.32F);
  }
  if (m_label != nullptr) {
    m_label->setMaxWidth(m_thumbFrameWidth);
  }

  layoutThumbOverlays();
}

void WallpaperTile::doLayout(Renderer& renderer) {
  Node::doLayout(renderer);
  if (m_current) {
    m_check->layout(renderer);
  }
  layoutThumbOverlays();
}

void WallpaperTile::setEntry(const WallpaperEntry& entry, Renderer& renderer) {
  const std::string pathString = entry.isDir ? std::string{} : entry.absPath.string();
  const bool sameEntry =
      m_hasEntry && m_entry.absPath == entry.absPath && m_entry.name == entry.name && m_entry.isDir == entry.isDir;
  if (sameEntry) {
    setVisible(true);
    refreshThumbnail(renderer);
    return;
  }

  if (m_thumbPath != pathString) {
    releaseThumbnail();
  }

  m_entry = entry;
  m_hasEntry = true;
  setVisible(true);
  m_label->setText(entry.isDir ? entry.name : entry.absPath.stem().string());
  m_folderGlyph->setVisible(entry.isDir);
  m_loadingGlyph->setVisible(false);
  m_thumbPath = pathString;
  if (entry.isDir) {
    m_thumb->clear(renderer);
    m_thumb->setVisible(false);
  } else {
    refreshThumbnail(renderer);
  }
  applyVisualState();
  layoutThumbOverlays();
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

void WallpaperTile::setSelected(bool selected) {
  if (m_selected == selected) {
    return;
  }
  m_selected = selected;
  applyVisualState();
}

void WallpaperTile::setCurrent(bool current) {
  if (m_current == current) {
    return;
  }
  m_current = current;
  applyVisualState();
}

void WallpaperTile::setHoveredVisual(bool hovered) {
  if (m_hoveredVisual == hovered) {
    return;
  }
  m_hoveredVisual = hovered;
  applyVisualState();
}

void WallpaperTile::applyVisualState() {
  m_check->setVisible(m_current);
  m_label->setColor(colorSpecFromRole(m_current ? ColorRole::Primary : ColorRole::OnSurfaceVariant));
  m_thumbHost->setFill(colorSpecFromRole(ColorRole::SurfaceContainer));
  const auto border = itemStateBorder(false, m_selected, m_hoveredVisual);
  const float width = (m_selected || m_hoveredVisual) ? Style::emphasizedBorderWidth : 0.0F;
  if (m_entry.isDir) {
    m_thumbHost->setBorder(border, width);
  } else {
    m_thumbHost->clearBorder();
  }
  m_thumb->setBorder(border, width);
}
