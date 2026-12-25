#include "shell/launcher/launcher_result_tiles.h"

#include "config/config_service.h"
#include "launcher/launcher_provider.h"
#include "render/core/renderer.h"
#include "shell/app_icon_colorization_settings.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace {

  float launcherIconSize(const LauncherListStyle& style) {
    return (style.compact ? Style::controlHeightSm - Style::spaceSm : Style::controlHeightSm) * style.scale;
  }

  float stableLabelHeight(const TextMetrics& metrics) { return std::round(metrics.bottom - metrics.top); }

  float launcherTextStackHeight(Renderer& renderer, const LauncherListStyle& style) {
    const float bodySize = Style::fontSizeBody * style.scale;
    float textHeight = stableLabelHeight(renderer.measureFont({.size = bodySize, .weight = FontWeight::SemiBold}));
    if (!style.compact) {
      const float captionSize = Style::fontSizeCaption * style.scale;
      textHeight += stableLabelHeight(renderer.measureFont({.size = captionSize}));
    }
    return textHeight;
  }

  float launcherRowPadding(const LauncherListStyle& style) {
    return (style.compact ? Style::spaceXs : Style::spaceSm) * style.scale;
  }

  float launcherGridPaddingY(const LauncherListStyle& style) {
    // Leave room for another full row in the Start Menu before stretching tiles to fill the panel.
    return (style.startMenu && !style.wallpaper ? Style::spaceXs : Style::spaceSm) * style.scale;
  }

  float launcherAppGridLabelHeight(Renderer& renderer, const LauncherListStyle& style, float wrapWidth) {
    const TextFont font{.size = Style::fontSizeCaption * style.scale};
    if (style.wallpaper) {
      return std::ceil(renderer.fontRowExtent(font));
    }
    const TextMetrics metrics = renderer.measureText("Ag\nyg", font, wrapWidth, 2, TextAlign::Center);
    const float actualHeight = metrics.bottom - metrics.top;
    const float inkSpan = std::max(0.0F, metrics.inkBottom - metrics.inkTop);
    const float rowExtent = renderer.fontRowExtent(font);
    return std::ceil(std::max({actualHeight, inkSpan, rowExtent * 2.0F}));
  }

  // Grid tiles and list rows recycle their image slots as results change.
  class LauncherResultIcon {
  public:
    void attach(Flex& parent, float size) {
      parent.addChild(ui::image({.out = &m_image, .width = size, .height = size, .visible = false}));
      parent.addChild(ui::glyph({.out = &m_glyph, .glyphSize = size, .visible = false}));
      m_image->setAsyncReadyCallback([this] {
        if (!m_source.icon.path.empty() && m_image->hasImage()) {
          showImage(true);
        }
      });
    }

    void bind(
        Renderer& renderer, const LauncherResult& result, const LauncherListStyle& style, float width, float height,
        float wallpaperRadius
    ) {
      const bool visible = style.showIcons && result.badge.empty();
      m_image->setParticipatesInLayout(visible);
      m_glyph->setParticipatesInLayout(visible);
      if (!visible) {
        m_source = {};
        m_image->clear(renderer);
        m_image->setVisible(false);
        m_glyph->setVisible(false);
        return;
      }

      m_image->setSize(width, height);
      m_image->setFit(style.wallpaper ? ImageFit::Cover : ImageFit::Contain);
      m_image->setStyleRadius(style.wallpaper ? wallpaperRadius : 0.0F, style.scale);
      m_image->setAppIconColorization(result.appId ? style.appIconColorizeTint : std::nullopt);
      m_glyph->setGlyphSize(height);
      m_glyph->setGlyph(result.glyphName.empty() ? "app-window" : result.glyphName);
      m_source = {{.path = result.iconPath}, result.iconPixels};
      m_targetSize = static_cast<int>(std::ceil(width));
      showImage(m_image->setSourceAppIcon(renderer, m_source, m_targetSize));
    }

    void refreshFile(Renderer& renderer) {
      if (!m_source.icon.path.empty()) {
        showImage(m_image->setSourceAppIcon(renderer, m_source, m_targetSize));
      }
    }

    void setColor(const ColorSpec& color) { m_glyph->setColor(color); }

  private:
    void showImage(bool ready) {
      m_image->setVisible(ready);
      m_glyph->setVisible(!ready);
    }

    Image* m_image = nullptr;
    Glyph* m_glyph = nullptr;
    ResolvedAppIcon m_source;
    int m_targetSize = 0;
  };

  class LauncherResultRow final : public Node {
  public:
    explicit LauncherResultRow(LauncherListStyle style) : m_style(style) {
      const float iconSize = launcherIconSize(m_style);
      const float gap = (m_style.compact ? Style::spaceSm : Style::spaceMd) * m_style.scale;
      const float paddingV = launcherRowPadding(m_style);
      auto row = ui::row(
          {.out = &m_row,
           .align = FlexAlign::Center,
           .gap = gap,
           .paddingV = paddingV,
           .paddingH = Style::spaceSm * m_style.scale,
           .styleRadius = Style::radiusMd,
           .styleRadiusScale = m_style.scale}
      );
      addChild(std::move(row));

      m_row->addChild(
          ui::box({
              .out = &m_badgeHost,
              .fill = clearColorSpec(),
              .visible = false,
              .participatesInLayout = false,
          })
      );
      m_badgeHost->addChild(
          ui::label({
              .out = &m_badgeLabel,
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .baselineMode = LabelBaselineMode::InkCentered,
              .participatesInLayout = false,
          })
      );

      m_icon.attach(*m_row, iconSize);

      m_row->addChild(
          ui::column(
              {
                  .out = &m_textCol,
                  .align = FlexAlign::Start,
                  .gap = 0.0F,
                  .flexGrow = 1.0F,
              },
              ui::label({
                  .out = &m_title,
                  .font = {.size = Style::fontSizeBody * m_style.scale, .weight = FontWeight::SemiBold},
                  .color = colorSpecFromRole(ColorRole::OnSurface),
                  .maxLines = 1,
                  .baselineMode = LabelBaselineMode::TextFixedHeight,
              }),
              ui::label({
                  .out = &m_subtitle,
                  .font = {.size = Style::fontSizeCaption * m_style.scale},
                  .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                  .maxLines = 1,
                  .baselineMode = LabelBaselineMode::TextFixedHeight,
              })
          )
      );

      m_row->addChild(
          ui::glyph({
              .out = &m_originGlyph,
              .glyph = "package",
              .glyphSize = Style::fontSizeBody * m_style.scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .visible = false,
          })
      );

      m_row->addChild(
          ui::glyph({
              .out = &m_pinnedGlyph,
              .glyph = "pin-filled",
              .glyphSize = Style::fontSizeBody * m_style.scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .visible = false,
          })
      );
    }

    void setListStyle(LauncherListStyle style) { m_style = style; }

    void bind(Renderer& renderer, const LauncherResult& result, float width, float height, ItemState state) {
      const float iconSize = launcherIconSize(m_style);
      const float imageWidth = m_style.wallpaper ? iconSize * 16.0F / 9.0F : iconSize;
      const bool badgeVisible = !result.badge.empty();

      setSize(width, height);
      m_row->setFrameSize(width, height);

      m_badgeHost->setVisible(badgeVisible);
      m_badgeHost->setParticipatesInLayout(badgeVisible);
      m_icon.bind(renderer, result, m_style, imageWidth, iconSize, Style::radiusSm);

      const bool showLeadingVisual = badgeVisible || m_style.showIcons;
      if (badgeVisible) {
        const float paddingV = launcherRowPadding(m_style);
        const float badgeSize = std::min(iconSize, std::max(0.0F, height - paddingV * 2.0F));
        m_badgeHost->setFrameSize(iconSize, badgeSize);
        m_badgeLabel->setText(launcherSingleLine(result.badge));
        m_badgeLabel->setFontSize(badgeSize * 0.8F);
        m_badgeLabel->measure(renderer);
        const float badgeExtent = std::max(m_badgeLabel->width(), m_badgeLabel->height());
        m_badgeLabel->setScale(badgeExtent > badgeSize ? badgeSize / badgeExtent : 1.0F);
        m_badgeLabel->setPosition(
            (iconSize - m_badgeLabel->width()) * 0.5F, (badgeSize - m_badgeLabel->height()) * 0.5F
        );
      }

      const float gap = (m_style.compact ? Style::spaceSm : Style::spaceMd) * m_style.scale;
      const float horizontalPad = Style::spaceSm * m_style.scale * 2.0F;
      const float leadingWidth = showLeadingVisual ? imageWidth + gap : 0.0F;
      const bool showPin = result.pinned && m_style.showPinMarker;
      const float pinnedWidth = showPin ? Style::fontSizeBody * m_style.scale + gap : 0.0F;
      m_pinnedGlyph->setGlyphSize(Style::fontSizeBody * m_style.scale);
      m_pinnedGlyph->setVisible(showPin);
      m_pinnedGlyph->setParticipatesInLayout(showPin);
      const bool hasOrigin = m_style.showAppOriginIndicator && !result.originGlyph.empty();
      if (hasOrigin) {
        m_originGlyph->setGlyph(result.originGlyph);
      }
      m_originGlyph->setGlyphSize(Style::fontSizeBody * m_style.scale);
      m_originGlyph->setVisible(hasOrigin);
      m_originGlyph->setParticipatesInLayout(hasOrigin);
      const float originWidth = hasOrigin ? Style::fontSizeBody * m_style.scale + gap : 0.0F;
      const float textWidth = std::max(0.0F, width - leadingWidth - pinnedWidth - originWidth - horizontalPad);
      m_title->setText(launcherSingleLine(result.title));
      m_title->setMaxWidth(textWidth);

      const bool showSubtitle = !m_style.compact && !result.subtitle.empty();
      if (!showSubtitle) {
        m_subtitle->setVisible(false);
        m_subtitle->setText("");
      } else {
        m_subtitle->setVisible(true);
        m_subtitle->setText(launcherSingleLine(result.subtitle));
        m_subtitle->setMaxWidth(textWidth);
      }

      const ItemPart parts[] = {
          {m_title},
          {m_badgeLabel},
          {m_subtitle, ColorRole::OnSurfaceVariant},
          {m_originGlyph, ColorRole::OnSurfaceVariant},
          {m_pinnedGlyph, ColorRole::OnSurfaceVariant}
      };
      m_icon.setColor(applyItemState(
          *m_row, state, parts,
          {.restFill = m_style.listItemBackground.value_or(clearColorSpec()), .scale = m_style.scale}
      ));
    }

  protected:
    void doLayout(Renderer& renderer) override {
      m_icon.refreshFile(renderer);
      Node::doLayout(renderer);
    }

  private:
    LauncherListStyle m_style{};
    Flex* m_row = nullptr;
    Box* m_badgeHost = nullptr;
    Label* m_badgeLabel = nullptr;
    LauncherResultIcon m_icon;
    Flex* m_textCol = nullptr;
    Label* m_title = nullptr;
    Label* m_subtitle = nullptr;
    Glyph* m_pinnedGlyph = nullptr;
    Glyph* m_originGlyph = nullptr;
  };

  class LauncherAppGridTile final : public Node {
  public:
    explicit LauncherAppGridTile(LauncherListStyle style) : m_style(style) {
      const float gap = Style::spaceXs * m_style.scale;
      const float padding = Style::spaceSm * m_style.scale;
      auto col = ui::column({
          .out = &m_col,
          .align = FlexAlign::Center,
          .gap = gap,
          .paddingV = launcherGridPaddingY(m_style),
          .paddingH = padding,
          .styleRadius = Style::radiusLg,
          .styleRadiusScale = m_style.scale,
          .fillWidth = true,
          .fillHeight = true,
      });
      addChild(std::move(col));

      addChild(
          ui::glyph({
              .out = &m_pinnedGlyph,
              .glyph = "pin-filled",
              .glyphSize = Style::fontSizeBody * m_style.scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .visible = false,
              .participatesInLayout = false,
          })
      );

      addChild(
          ui::glyph({
              .out = &m_originGlyph,
              .glyph = "package",
              .glyphSize = Style::fontSizeBody * m_style.scale,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .visible = false,
              .participatesInLayout = false,
          })
      );

      m_col->addChild(
          ui::box({
              .out = &m_badgeHost,
              .fill = clearColorSpec(),
              .width = launcherGridIconSize(m_style),
              .height = launcherGridIconSize(m_style),
              .visible = false,
              .participatesInLayout = false,
          })
      );
      m_badgeHost->addChild(
          ui::label({
              .out = &m_badgeLabel,
              .baselineMode = LabelBaselineMode::InkCentered,
              .participatesInLayout = false,
          })
      );

      m_icon.attach(*m_col, launcherGridIconSize(m_style));

      m_col->addChild(
          ui::label({
              .out = &m_title,
              .font = {.size = Style::fontSizeCaption * m_style.scale, .weight = FontWeight::Normal},
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .maxLines = 2,
              .configure = [](Label& label) { label.setTextAlign(TextAlign::Center); },
          })
      );
    }

    void setListStyle(LauncherListStyle style) { m_style = style; }

    void bind(Renderer& renderer, const LauncherResult& result, float width, float height, ItemState state) {
      const float iconSize = launcherGridIconSize(m_style);
      const float previewWidth =
          m_style.wallpaper ? std::max(iconSize, width - 2 * Style::spaceSm * m_style.scale) : iconSize;
      m_title->setMaxLines(m_style.wallpaper ? 1 : 2);
      m_title->setEllipsize(m_style.wallpaper ? TextEllipsize::Middle : TextEllipsize::End);
      const bool badgeVisible = !result.badge.empty();

      setSize(width, height);
      m_col->setSize(width, height);
      const float space = std::max(0.0F, height - launcherAppGridCellHeightEstimate(m_style));
      m_col->setPadding(launcherGridPaddingY(m_style) + space * 0.5F, Style::spaceSm * m_style.scale);

      const float pinSize = Style::fontSizeBody * m_style.scale;
      const float padding = Style::spaceSm * m_style.scale;
      m_pinnedGlyph->setGlyphSize(pinSize);
      m_pinnedGlyph->setVisible(result.pinned && m_style.showPinMarker);
      m_pinnedGlyph->setPosition(Style::rtl() ? padding : width - padding - pinSize, padding);
      m_pinnedGlyph->setFrameSize(pinSize, pinSize);
      const bool hasOrigin = m_style.showAppOriginIndicator && !result.originGlyph.empty();
      if (hasOrigin) {
        m_originGlyph->setGlyph(result.originGlyph);
      }
      m_originGlyph->setGlyphSize(pinSize);
      m_originGlyph->setVisible(hasOrigin);
      m_originGlyph->setPosition(Style::rtl() ? padding : width - padding - pinSize, height - padding - pinSize);
      m_originGlyph->setFrameSize(pinSize, pinSize);

      m_icon.bind(renderer, result, m_style, previewWidth, iconSize, Style::radiusMd);
      m_badgeHost->setVisible(badgeVisible);
      m_badgeHost->setParticipatesInLayout(badgeVisible);

      if (badgeVisible) {
        m_badgeHost->setFrameSize(iconSize, iconSize);
        m_badgeLabel->setText(launcherSingleLine(result.badge));
        m_badgeLabel->setFontSize(iconSize * 0.8F);
        m_badgeLabel->setMaxWidth(iconSize);
        m_badgeLabel->measure(renderer);
        m_badgeLabel->setPosition(
            (iconSize - m_badgeLabel->width()) * 0.5F, (iconSize - m_badgeLabel->height()) * 0.5F
        );
      }

      const float horizontalPad = Style::spaceSm * m_style.scale * 2.0F;
      const float textWidth = std::max(0.0F, width - horizontalPad);
      m_title->setText(launcherSingleLine(result.title));
      m_title->setMaxWidth(textWidth);

      const ItemPart parts[] = {
          {m_title},
          {m_badgeLabel},
          {m_originGlyph, ColorRole::OnSurfaceVariant},
          {m_pinnedGlyph, ColorRole::OnSurfaceVariant}
      };
      m_icon.setColor(applyItemState(
          *m_col, state, parts,
          {.restFill = m_style.listItemBackground.value_or(clearColorSpec()), .scale = m_style.scale}
      ));
    }

  protected:
    void doLayout(Renderer& renderer) override {
      m_col->setSize(width(), height());
      m_icon.refreshFile(renderer);
      Node::doLayout(renderer);
    }

  private:
    LauncherListStyle m_style{};
    Flex* m_col = nullptr;
    Box* m_badgeHost = nullptr;
    Label* m_badgeLabel = nullptr;
    LauncherResultIcon m_icon;
    Glyph* m_pinnedGlyph = nullptr;
    Glyph* m_originGlyph = nullptr;
    Label* m_title = nullptr;
  };

} // namespace

float launcherGridIconSize(const LauncherListStyle& style) {
  if (style.wallpaper) {
    return (style.compact ? Style::controlHeightSm : Style::controlHeight) * 2 * style.scale;
  }
  return (style.compact ? Style::controlHeightSm : Style::controlHeightLg) * style.scale;
}

float launcherRowHeight(Renderer& renderer, const LauncherListStyle& style) {
  const float paddingY = launcherRowPadding(style);
  const float textHeight = launcherTextStackHeight(renderer, style);
  if (!style.showIcons) {
    return std::ceil(textHeight + paddingY * 2.0F);
  }
  return std::ceil(std::max(launcherIconSize(style), textHeight) + paddingY * 2.0F);
}

float launcherRowHeightEstimate(const LauncherListStyle& style) {
  const float paddingY = launcherRowPadding(style);
  const float bodySize = Style::fontSizeBody * style.scale;
  const float captionSize = Style::fontSizeCaption * style.scale;
  const float textHeight = bodySize + (style.compact ? 0.0F : captionSize);
  if (!style.showIcons) {
    return std::ceil(textHeight + paddingY * 2.0F);
  }
  return std::ceil(std::max(launcherIconSize(style), textHeight) + paddingY * 2.0F);
}

float launcherAppGridCellHeight(Renderer& renderer, const LauncherListStyle& style, float wrapWidth) {
  const float paddingY = launcherGridPaddingY(style);
  const float gap = Style::spaceXs * style.scale;
  const float iconSize = launcherGridIconSize(style);
  const float labelHeight = launcherAppGridLabelHeight(renderer, style, wrapWidth);
  return std::ceil(paddingY * 2.0F + iconSize + gap + labelHeight);
}

float launcherAppGridCellHeightEstimate(const LauncherListStyle& style) {
  const float paddingY = launcherGridPaddingY(style);
  const float gap = Style::spaceXs * style.scale;
  const float iconSize = launcherGridIconSize(style);
  const float labelHeight = Style::fontSizeCaption * style.scale * (style.wallpaper ? 1.2F : 2.4F);
  return std::ceil(paddingY * 2.0F + iconSize + gap + labelHeight);
}

LauncherListStyle launcherListStyleFrom(const ConfigService& config, float scale, float cardOpacity) {
  const auto& shell = config.config().shell;
  return {
      .scale = scale,
      .showIcons = shell.launcher.showIcons,
      .showAppOriginIndicator = shell.launcher.showAppOriginIndicator,
      .compact = shell.launcher.compact,
      .startMenu = shell.launcher.layout == ShellConfig::LauncherLayout::StartMenu,
      .appIconColorizeTint = effectiveShellAppIconColorizationTint(shell, shell.launcher.colorizeIcons),
      .listItemBackground = shell.panel.listItemBackground
          ? std::optional(colorSpecFromRole(ColorRole::SurfaceContainer, cardOpacity))
          : std::nullopt,
  };
}

std::string launcherSingleLine(std::string_view text) {
  std::string preview;
  preview.reserve(text.size());
  bool lastWasSpace = false;
  for (const char c : text) {
    const bool whitespace = c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\v';
    if (whitespace) {
      if (!lastWasSpace) {
        preview.push_back(' ');
        lastWasSpace = true;
      }
      continue;
    }
    preview.push_back(c);
    lastWasSpace = c == ' ';
  }
  return preview;
}

LauncherResultAdapter::LauncherResultAdapter(
    LauncherResultLayout layout, LauncherListStyle style, const std::vector<LauncherResult>& results,
    Callbacks callbacks
)
    : m_layout(layout), m_style(style), m_results(results), m_callbacks(std::move(callbacks)) {}

bool LauncherResultAdapter::setReorderEnabled(bool enabled) {
  if (m_reorderEnabled == enabled) {
    return false;
  }
  m_reorderEnabled = enabled;
  return true;
}

std::size_t LauncherResultAdapter::itemCount() const { return m_results.size(); }

std::unique_ptr<Node> LauncherResultAdapter::createTile() {
  if (m_layout == LauncherResultLayout::Grid) {
    return std::make_unique<LauncherAppGridTile>(m_style);
  }
  return std::make_unique<LauncherResultRow>(m_style);
}

void LauncherResultAdapter::bindTile(Node& tile, std::size_t index, ItemState state) {
  if (m_renderer == nullptr || index >= m_results.size()) {
    return;
  }
  state.dropTarget = m_dropIndex == index;
  const auto bind = [&](auto& typed) {
    typed.setListStyle(m_style);
    typed.bind(*m_renderer, m_results[index], tile.width(), tile.height(), state);
  };
  if (m_layout == LauncherResultLayout::Grid) {
    bind(static_cast<LauncherAppGridTile&>(tile));
  } else {
    bind(static_cast<LauncherResultRow&>(tile));
  }
}

std::string LauncherResultAdapter::itemTooltip(std::size_t index) const {
  if (index >= m_results.size() || m_results[index].originGlyph.empty()) {
    return {};
  }
  return m_results[index].origin;
}

std::optional<TooltipAnchorInsets> LauncherResultAdapter::itemTooltipAnchorInsets(
    std::size_t index, float cellWidth, float cellHeight, bool /*overlayHovered*/
) const {
  if (index >= m_results.size() || m_results[index].originGlyph.empty()) {
    return std::nullopt;
  }
  const float glyphSize = Style::fontSizeBody * m_style.scale;
  const float padding = Style::spaceSm * m_style.scale;
  float left = std::max(0.0F, cellWidth - padding - glyphSize);
  float top = std::max(0.0F, cellHeight - padding - glyphSize);
  if (m_layout == LauncherResultLayout::List) {
    const float gap = (m_style.compact ? Style::spaceSm : Style::spaceMd) * m_style.scale;
    const float pinnedWidth = m_results[index].pinned && m_style.showPinMarker ? glyphSize + gap : 0.0F;
    left = std::max(padding, cellWidth - padding - pinnedWidth - glyphSize);
    top = std::max(0.0F, (cellHeight - glyphSize) * 0.5F);
  }
  return TooltipAnchorInsets{
      .top = top,
      .right = std::max(0.0F, cellWidth - left - glyphSize),
      .bottom = std::max(0.0F, cellHeight - top - glyphSize),
      .left = left,
  };
}

bool LauncherResultAdapter::overlayHitTest(
    std::size_t index, float /*cellLocalX*/, float /*cellLocalY*/, float /*cellWidth*/, float /*cellHeight*/
) const {
  return isReorderable(index);
}

bool LauncherResultAdapter::onPointerPress(
    std::size_t index, float /*cellLocalX*/, float /*cellLocalY*/, float /*cellWidth*/, float /*cellHeight*/
) {
  if (!isReorderable(index)) {
    return false;
  }
  m_dragSourceIndex = index;
  m_dropIndex.reset();
  m_dragging = false;
  return true;
}

bool LauncherResultAdapter::onPointerDrag(
    std::optional<std::size_t> index, float /*localX*/, float /*localY*/, float /*cellWidth*/, float /*cellHeight*/
) {
  if (!m_dragSourceIndex.has_value()) {
    return false;
  }
  m_dragging = true;

  const std::optional<std::size_t> nextTarget =
      index.has_value() && *index != *m_dragSourceIndex && isReorderable(*index) ? index : std::nullopt;
  if (nextTarget == m_dropIndex) {
    return false;
  }
  m_dropIndex = nextTarget;
  return true;
}

VirtualGridAdapter::PointerReleaseResult LauncherResultAdapter::onPointerRelease(std::optional<std::size_t> /*index*/) {
  const auto sourceIndex = m_dragSourceIndex;
  const auto targetIndex = m_dropIndex;
  const bool reordered = m_dragging && sourceIndex.has_value() && targetIndex.has_value();
  const bool activated = !m_dragging && sourceIndex.has_value();
  onPointerCancel();
  if (reordered) {
    m_callbacks.reorder(*sourceIndex, *targetIndex);
  }
  return {
      .rebind = sourceIndex.has_value() || targetIndex.has_value(),
      .activateIndex = activated ? sourceIndex : std::nullopt,
  };
}

void LauncherResultAdapter::onPointerCancel() {
  m_dragSourceIndex.reset();
  m_dropIndex.reset();
  m_dragging = false;
}

void LauncherResultAdapter::onActivate(std::size_t index) { m_callbacks.activate(index); }

void LauncherResultAdapter::onSecondaryActivate(std::size_t index, float anchorX, float anchorY) {
  m_callbacks.secondaryActivate(index, anchorX, anchorY);
}

bool LauncherResultAdapter::isReorderable(std::size_t index) const {
  return m_reorderEnabled && index < m_results.size() && m_results[index].pinned;
}
