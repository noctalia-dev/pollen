#include "shell/clipboard/clipboard_list_adapter.h"

#include "render/core/color.h"
#include "render/core/renderer.h"
#include "render/core/texture_manager.h"
#include "render/scene/input_area.h"
#include "shell/clipboard/clipboard_entry_text.h"
#include "shell/clipboard/clipboard_history.h"
#include "shell/panel/panel_manager.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/item_state.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace {

  constexpr float kListGlyphSize = Style::fontSizeHeader;
  constexpr float kListThumbSize = Style::controlHeightSm;
  constexpr float kListPinGlyphSize = Style::baseGlyphSize;
  constexpr float kTextGap = Style::spaceXs * 0.5F;

  class ClipboardListRow final : public InputArea {
  public:
    ClipboardListRow(float scale, std::optional<ColorSpec> listItemBackground)
        : m_scale(scale), m_listItemBackground(listItemBackground) {
      setVisible(false);

      addChild(
          ui::box({
              .out = &m_background,
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = scale,
          })
      );

      auto row = ui::row(
          {.out = &m_row,
           .align = FlexAlign::Center,
           .gap = Style::spaceMd * scale,
           .paddingV = Style::spaceXs * scale,
           .paddingH = Style::spaceSm * scale}
      );
      addChild(std::move(row));

      m_row->addChild(
          ui::row({
              .out = &m_lead,
              .align = FlexAlign::Center,
              .justify = FlexJustify::Center,
          })
      );

      m_lead->addChild(
          ui::image({
              .out = &m_image,
              .fit = ImageFit::Cover,
              .styleRadius = Style::radiusSm,
              .styleRadiusScale = scale,
              .visible = false,
              .configure = [this](Image& image) {
                image.setAsyncReadyCallback([this] {
                  setThumbnailVisible(m_image->hasImage());
                  PanelManager::instance().refresh();
                });
              },
          })
      );

      m_lead->addChild(
          ui::glyph({
              .out = &m_glyph,
              .glyphSize = kListGlyphSize * scale,
          })
      );

      m_lead->addChild(
          ui::box({
              .out = &m_colorSwatch,
              .styleRadius = Style::radiusSm,
              .styleRadiusScale = scale,
              .visible = false,
              .participatesInLayout = false,
          })
      );

      m_row->addChild(
          ui::column(
              {
                  .align = FlexAlign::Start,
                  .gap = kTextGap * scale,
                  .flexGrow = 1.0F,
              },
              ui::label({
                  .out = &m_title,
                  .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold},
                  .maxLines = 1,
                  .baselineMode = LabelBaselineMode::TextFixedHeight,
                  .configure = [](Label& label) { label.setHitTestVisible(false); },
              }),
              ui::label({
                  .out = &m_meta,
                  .font = {.size = Style::fontSizeCaption * scale},
                  .maxLines = 1,
                  .baselineMode = LabelBaselineMode::TextFixedHeight,
                  .configure = [](Label& label) { label.setHitTestVisible(false); },
              })
          )
      );

      m_row->addChild(
          ui::glyph({
              .out = &m_pinGlyph,
              .glyph = "pinned",
              .glyphSize = kListPinGlyphSize * scale,
              .visible = false,
              .participatesInLayout = false,
              .configure = [](Glyph& glyph) { glyph.setHitTestVisible(false); },
          })
      );
    }

    void bind(
        Renderer& renderer, const ClipboardEntry& entry, float width, float height, ItemState state,
        std::string imageSource, const ClipboardThumbnailer::Thumbnail* thumbnail
    ) {
      m_isImage = entry.isImage();
      m_pinGlyph->setVisible(entry.pinned);
      m_pinGlyph->setParticipatesInLayout(entry.pinned);
      setVisible(true);
      setEnabled(true);
      setSize(width, height);

      if (m_imageSource != imageSource || m_thumbnail != thumbnail) {
        m_image->clear(renderer);
        m_image->setVisible(false);
        m_imageSource = std::move(imageSource);
        m_thumbnail = thumbnail;
        m_thumbnailApplied = false;
      }

      m_title->setText(clipboard_entry_text::title(entry));
      m_meta->setText(formatTimeAgo(entry.capturedAt));

      m_glyph->setGlyph(m_isImage ? "photo" : clipboard_entry_text::isLink(entry.textPreview) ? "link" : "align-left");

      Color parsedColor;
      const bool isColor = !m_isImage && tryParseCssColor(entry.textPreview, parsedColor);

      if (isColor) {
        m_colorSwatch->setFill(fixedColorSpec(parsedColor));
      }
      m_colorSwatch->setVisible(isColor);
      m_colorSwatch->setParticipatesInLayout(isColor);
      refreshThumbnail(renderer);
      const ItemPart parts[] = {
          {m_title},
          {m_meta, ColorRole::OnSurfaceVariant},
          {m_glyph, ColorRole::OnSurfaceVariant},
          {m_pinGlyph, ColorRole::Primary}
      };
      applyItemState(
          *m_background, state, parts, {.restFill = m_listItemBackground.value_or(clearColorSpec()), .scale = m_scale}
      );
      layout(renderer);
    }

  private:
    void setThumbnailVisible(bool visible) {
      m_image->setVisible(visible);
      const bool showGlyph = !visible && !m_colorSwatch->visible();
      m_glyph->setVisible(showGlyph);
      m_glyph->setParticipatesInLayout(showGlyph);
    }

    void refreshThumbnail(Renderer& renderer) {
      if (!m_isImage || (m_imageSource.empty() && m_thumbnail == nullptr)) {
        m_image->clear(renderer);
        setThumbnailVisible(false);
        return;
      }

      bool ready = false;
      if (m_thumbnail != nullptr) {
        if (!m_thumbnailApplied) {
          m_thumbnailApplied = m_image->setSourceRaw(
              renderer, m_thumbnail->rgba.data(), m_thumbnail->rgba.size(), m_thumbnail->width, m_thumbnail->height,
              m_thumbnail->width * 4, PixmapFormat::RGBA
          );
        }
        ready = m_thumbnailApplied;
      } else {
        const int targetSize = static_cast<int>(std::ceil(kListThumbSize * m_scale));
        ready = m_image->setSourceFile(renderer, m_imageSource, {.targetSize = targetSize});
      }
      setThumbnailVisible(ready);
    }

    void doLayout(Renderer& renderer) override {
      const float thumbPx = kListThumbSize * m_scale;
      const float rowW = width();
      const float rowH = height();
      m_background->setPosition(0.0F, 0.0F);
      m_background->setSize(rowW, rowH);
      m_row->setPosition(0.0F, 0.0F);
      m_row->setSize(rowW, rowH);
      m_lead->setSize(thumbPx, thumbPx);
      m_lead->setMinWidth(thumbPx);
      m_lead->setMinHeight(thumbPx);
      m_image->setSize(thumbPx, thumbPx);
      if (m_colorSwatch->visible()) {
        const float swatchPx = thumbPx - Style::spaceXs * m_scale;
        m_colorSwatch->setSize(swatchPx, swatchPx);
      }
      const float pinW = m_pinGlyph->visible() ? kListPinGlyphSize * m_scale + Style::spaceMd * m_scale : 0.0F;
      const float textWidth =
          std::max(0.0F, rowW - thumbPx - pinW - Style::spaceMd * m_scale - Style::spaceSm * m_scale * 2.0F);
      m_title->setMaxWidth(textWidth);
      m_meta->setMaxWidth(textWidth);

      InputArea::doLayout(renderer);
    }

    float m_scale = 1.0F;
    std::optional<ColorSpec> m_listItemBackground;
    Box* m_background = nullptr;
    Flex* m_row = nullptr;
    Flex* m_lead = nullptr;
    Image* m_image = nullptr;
    Glyph* m_glyph = nullptr;
    Box* m_colorSwatch = nullptr;
    Glyph* m_pinGlyph = nullptr;
    Label* m_title = nullptr;
    Label* m_meta = nullptr;
    bool m_isImage = false;
    std::string m_imageSource;
    const ClipboardThumbnailer::Thumbnail* m_thumbnail = nullptr;
    bool m_thumbnailApplied = false;
  };

} // namespace

// Row height derives from measured font metrics so fonts with oversized
// declared line extents still fit the title + meta stack.
float clipboardListRowHeight(Renderer& renderer, float scale) {
  const TextMetrics title = renderer.measureFont({.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold});
  const TextMetrics meta = renderer.measureFont({.size = Style::fontSizeCaption * scale});
  const float textHeight = std::round(title.bottom - title.top) + std::round(meta.bottom - meta.top);
  return std::ceil(std::max(kListThumbSize * scale, textHeight + kTextGap * scale) + Style::spaceSm * scale * 2.0F);
}

ClipboardListAdapter::ClipboardListAdapter(
    float scale, ClipboardHistory& history, const std::vector<std::size_t>& filteredIndices,
    std::optional<ColorSpec> listItemBackground, std::function<void(std::size_t)> activate
)
    : m_scale(scale), m_history(history), m_filteredIndices(filteredIndices), m_listItemBackground(listItemBackground),
      m_activate(std::move(activate)) {}

std::unique_ptr<Node> ClipboardListAdapter::createTile() {
  return std::make_unique<ClipboardListRow>(m_scale, m_listItemBackground);
}

void ClipboardListAdapter::bindTile(Node& tile, std::size_t index, ItemState state) {
  const std::size_t historyIndex = m_filteredIndices[index];
  const auto& entries = m_history.entries();
  // The history can shrink before the panel filters it again.
  if (historyIndex >= entries.size()) {
    return;
  }
  const ClipboardEntry& entry = entries[historyIndex];
  auto& row = static_cast<ClipboardListRow&>(tile);
  std::string imageSource;
  const ClipboardThumbnailer::Thumbnail* thumbnail = nullptr;
  if (entry.isImage()) {
    // Thumbnails are applied as raw pixels, so size them for the output's buffer scale.
    const float renderScale = m_renderer->renderScale() > 0.0F ? m_renderer->renderScale() : 1.0F;
    const int targetPx = static_cast<int>(std::ceil(kListThumbSize * m_scale * renderScale));
    if (const auto lookup = m_history.imageThumbnail(historyIndex, targetPx); lookup.supported) {
      thumbnail = lookup.thumbnail;
    } else {
      imageSource = m_history.imageDataUri(historyIndex).value_or("");
    }
  }
  row.bind(*m_renderer, entry, row.width(), row.height(), state, std::move(imageSource), thumbnail);
}
