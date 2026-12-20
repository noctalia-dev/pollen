#include "shell/clipboard/clipboard_panel.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "render/core/async_texture_cache.h"
#include "render/core/color.h"
#include "render/core/renderer.h"
#include "render/core/texture_manager.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "shell/panel/panel_manager.h"
#include "shell/wayland/clipboard_service.h"
#include "system/process/process.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <ctime>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace {

  constexpr float kListGlyphSize = Style::fontSizeHeader;
  constexpr float kListThumbSize = Style::controlHeightSm;
  constexpr float kListPinGlyphSize = Style::baseGlyphSize;
  constexpr float kPreviewPlaceholderGlyphSize = Style::controlHeightLg;
  constexpr float kTextGap = Style::spaceXs * 0.5F;
  constexpr std::size_t kListOverscanRows = 3;
  constexpr auto kPreviewPayloadDebounceInterval = std::chrono::milliseconds(75);
  constexpr auto kFilterDebounceInterval = std::chrono::milliseconds(120);
  constexpr Logger kLog("clipboard");

  // Row height derives from measured font metrics so fonts with oversized
  // declared line extents still fit the title + meta stack.
  float listRowHeight(Renderer& renderer, float scale) {
    const TextMetrics title = renderer.measureFont(Style::fontSizeBody * scale, {FontWeight::SemiBold});
    const TextMetrics meta = renderer.measureFont(Style::fontSizeCaption * scale, {FontWeight::Normal});
    const float textHeight = std::round(title.bottom - title.top) + std::round(meta.bottom - meta.top);
    return std::ceil(std::max(kListThumbSize * scale, textHeight + kTextGap * scale) + Style::spaceSm * scale * 2.0F);
  }

  bool isDescendantOf(const Node* node, const Node* ancestor) {
    if (node == nullptr || ancestor == nullptr) {
      return false;
    }
    for (const Node* current = node; current != nullptr; current = current->parent()) {
      if (current == ancestor) {
        return true;
      }
    }
    return false;
  }

  void replaceAll(std::string& text, std::string_view needle, std::string_view replacement) {
    if (needle.empty()) {
      return;
    }

    std::size_t pos = 0;
    while ((pos = text.find(needle, pos)) != std::string::npos) {
      text.replace(pos, needle.size(), replacement);
      pos += replacement.size();
    }
  }

  std::string buildImageActionCommand(std::string command, std::string_view imagePath) {
    const bool hasPathPlaceholder = command.contains("{path}");
    const bool hasStdinPlaceholder = command.contains("{stdin}");
    const std::string quotedPath = StringUtils::shellQuote(imagePath);

    if (hasPathPlaceholder) {
      replaceAll(command, "{path}", quotedPath);
    }
    if (hasStdinPlaceholder) {
      replaceAll(command, "{stdin}", "-");
    }

    if (!hasPathPlaceholder || hasStdinPlaceholder) {
      return "cat -- " + quotedPath + " | " + command;
    }
    return command;
  }

  std::string collapseWhitespace(std::string_view text) {
    std::string out;
    out.reserve(text.size());

    bool lastWasSpace = true;
    for (char ch : text) {
      const bool isWhitespace = (ch == ' ' || ch == '\n' || ch == '\t' || ch == '\r');
      if (isWhitespace) {
        if (!lastWasSpace) {
          out.push_back(' ');
        }
        lastWasSpace = true;
        continue;
      }
      out.push_back(ch);
      lastWasSpace = false;
    }

    if (!out.empty() && out.back() == ' ') {
      out.pop_back();
    }
    return out;
  }

  std::string formatBytes(std::size_t bytes) {
    const char* units[] = {"B", "KB", "MB", "GB"};
    auto value = static_cast<double>(bytes);
    std::size_t unitIndex = 0;
    while (value >= 1024.0 && unitIndex + 1 < std::size(units)) {
      value /= 1024.0;
      ++unitIndex;
    }

    char buffer[32];
    if (unitIndex == 0) {
      std::snprintf(buffer, sizeof(buffer), "%zu %s", bytes, units[unitIndex]);
    } else {
      std::snprintf(buffer, sizeof(buffer), "%.1F %s", value, units[unitIndex]);
    }
    return buffer;
  }

  // "image/heic" -> "HEIC", "image/svg+xml" -> "SVG".
  std::string imageFormatLabel(std::string_view mimeType) {
    const std::size_t slash = mimeType.find('/');
    if (slash == std::string_view::npos) {
      return {};
    }
    std::string_view subtype = mimeType.substr(slash + 1);
    subtype = subtype.substr(0, subtype.find('+'));
    std::string label(subtype);
    std::ranges::transform(label, label.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return label;
  }

  std::string formatPreviewMeta(const ClipboardEntry& entry, int imageWidth = 0, int imageHeight = 0) {
    std::string meta = formatBytes(entry.byteSize);
    if (entry.isImage()) {
      if (const std::string format = imageFormatLabel(entry.dataMimeType); !format.empty()) {
        meta += "  •  " + format;
      }
    }
    if (imageWidth > 0 && imageHeight > 0) {
      meta += "  •  " + std::to_string(imageWidth) + " × " + std::to_string(imageHeight);
    }
    return meta;
  }

  std::string entryTitle(const ClipboardEntry& entry) {
    if (!entry.textPreview.empty()) {
      return collapseWhitespace(entry.textPreview);
    }
    if (entry.isImage()) {
      return i18n::tr("clipboard.entry.image");
    }
    return entry.dataMimeType.empty() ? i18n::tr("clipboard.entry.title") : entry.dataMimeType;
  }

  bool isLink(std::string_view text) {
    text = StringUtils::trimView(text);
    return (text.starts_with("https://") || text.starts_with("http://"))
        && text.find_first_of(" \t\n\r") == std::string_view::npos;
  }

  std::string previewTitle(const ClipboardEntry& entry, bool isColor) {
    if (entry.isImage()) {
      return i18n::tr("clipboard.entry.image");
    }
    if (isColor) {
      return i18n::tr("clipboard.preview.color-title");
    }
    return isLink(entry.textPreview) ? i18n::tr("clipboard.preview.link-title")
                                     : i18n::tr("clipboard.preview.text-title");
  }

  std::unique_ptr<Button> actionButton(
      float scale, Button** out, std::string glyph, std::string label, std::function<void()> onClick,
      bool iconOnly = false
  ) {
    ui::ButtonProps props{
        .out = out,
        .glyph = std::move(glyph),
        .fontSize = Style::fontSizeBody * scale,
        .glyphSize = Style::fontSizeHeader * scale,
        .controlHeight = Style::controlHeightSm * scale,
        .variant = ButtonVariant::Ghost,
        .paddingV = 0,
        .paddingH = (iconOnly ? Style::spaceXs : Style::spaceSm) * scale,
        .gap = Style::spaceSm * scale,
        .styleRadius = Style::radiusMd,
        .styleRadiusScale = scale,
        .onClick = std::move(onClick),
    };
    if (iconOnly) {
      props.width = Style::controlHeightSm * scale;
      props.tooltip = std::move(label);
    } else {
      props.text = std::move(label);
    }
    return ui::button(std::move(props));
  }

  std::unique_ptr<Flex> confirmation(
      float scale, Flex** out, std::string title, std::string description, Label** detail, std::unique_ptr<Flex> actions
  ) {
    return ui::column(
        {.out = out, .align = FlexAlign::Stretch, .gap = Style::spaceSm * scale, .visible = false},
        ui::row(
            {.align = FlexAlign::Center, .gap = Style::spaceMd * scale},
            ui::glyph(
                {.glyph = "alert-triangle",
                 .glyphSize = Style::fontSizeHeader * scale,
                 .color = colorSpecFromRole(ColorRole::Error)}
            ),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = kTextGap * scale, .flexGrow = 1.0F},
                ui::label(
                    {.text = std::move(title),
                     .fontSize = Style::fontSizeBody * scale,
                     .fontWeight = FontWeight::SemiBold,
                     .color = colorSpecFromRole(ColorRole::OnSurface)}
                ),
                ui::label(
                    {.out = detail,
                     .text = std::move(description),
                     .fontSize = Style::fontSizeCaption * scale,
                     .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                     .maxLines = 3}
                )
            ),
            std::move(actions)
        ),
        ui::separator({})
    );
  }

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
                  .fontSize = Style::fontSizeBody * scale,
                  .fontWeight = FontWeight::SemiBold,
                  .maxLines = 1,
                  .baselineMode = LabelBaselineMode::TextFixedHeight,
                  .configure = [](Label& label) { label.setHitTestVisible(false); },
              }),
              ui::label({
                  .out = &m_meta,
                  .fontSize = Style::fontSizeCaption * scale,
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
        Renderer& renderer, const ClipboardEntry& entry, float width, float height, bool selected, bool hovered,
        std::string imageSource, const ClipboardThumbnailer::Thumbnail* thumbnail
    ) {
      m_selected = selected;
      m_hovered = hovered;
      m_isImage = entry.isImage();
      m_pinned = entry.pinned;
      setVisible(true);
      setEnabled(true);
      setSize(width, height);

      if (m_imageSource != imageSource || m_thumbnail != thumbnail) {
        if (m_image != nullptr) {
          m_image->clear(renderer);
          m_image->setVisible(false);
        }
        m_imageSource = std::move(imageSource);
        m_thumbnail = thumbnail;
        m_thumbnailApplied = false;
      }

      m_title->setText(entryTitle(entry));
      m_meta->setText(formatTimeAgo(entry.capturedAt));

      if (m_glyph != nullptr) {
        m_glyph->setGlyph(m_isImage ? "photo" : isLink(entry.textPreview) ? "link" : "align-left");
      }

      Color parsedColor;
      const bool isColor = !m_isImage && tryParseCssColor(entry.textPreview, parsedColor);

      if (m_colorSwatch != nullptr) {
        if (isColor) {
          m_colorSwatch->setFill(fixedColorSpec(parsedColor));
        }
        m_colorSwatch->setVisible(isColor);
        m_colorSwatch->setParticipatesInLayout(isColor);
      }
      refreshThumbnail(renderer);
      applyVisualState();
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
      if (m_background != nullptr) {
        m_background->setPosition(0.0F, 0.0F);
        m_background->setSize(rowW, rowH);
      }
      if (m_row != nullptr) {
        m_row->setPosition(0.0F, 0.0F);
        m_row->setSize(rowW, rowH);
      }
      if (m_lead != nullptr) {
        m_lead->setSize(thumbPx, thumbPx);
        m_lead->setMinWidth(thumbPx);
        m_lead->setMinHeight(thumbPx);
      }
      if (m_image != nullptr) {
        m_image->setSize(thumbPx, thumbPx);
      }
      if (m_colorSwatch != nullptr && m_colorSwatch->visible()) {
        const float swatchPx = thumbPx - Style::spaceXs * m_scale;
        m_colorSwatch->setSize(swatchPx, swatchPx);
      }
      if (m_title != nullptr && m_meta != nullptr) {
        const float pinW = m_pinned ? kListPinGlyphSize * m_scale + Style::spaceMd * m_scale : 0.0F;
        const float textWidth =
            std::max(0.0F, rowW - thumbPx - pinW - Style::spaceMd * m_scale - Style::spaceSm * m_scale * 2.0F);
        m_title->setMaxWidth(textWidth);
        m_meta->setMaxWidth(textWidth);
      }

      InputArea::doLayout(renderer);
    }

    void applyVisualState() {
      if (m_background == nullptr || m_glyph == nullptr || m_title == nullptr || m_meta == nullptr) {
        return;
      }

      // The selected entry is the keyboard cursor (Enter or a click on it pastes): highlighted fill under the ring.
      const ItemStateColors colors = m_selected
          ? highlightedItemColors()
          : itemStateColors(
                false, m_hovered,
                {m_listItemBackground.value_or(clearColorSpec()), colorSpecFromRole(ColorRole::OnSurface)}
            );
      m_background->setFill(colors.fill);
      if (m_selected && InputDispatcher::keyboardModality()) {
        m_background->setBorder(focusRingColorSpec(), Style::focusRingWidth * m_scale);
      } else {
        m_background->clearBorder();
      }

      const bool active = m_selected || m_hovered;
      m_glyph->setColor(active ? colors.label : colorSpecFromRole(ColorRole::OnSurfaceVariant));
      m_title->setColor(colors.label);
      m_meta->setColor(active ? colors.label : colorSpecFromRole(ColorRole::OnSurfaceVariant));
      if (m_pinGlyph != nullptr) {
        m_pinGlyph->setVisible(m_pinned);
        m_pinGlyph->setParticipatesInLayout(m_pinned);
        m_pinGlyph->setColor(active ? colors.label : colorSpecFromRole(ColorRole::Primary));
      }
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
    bool m_selected = false;
    bool m_hovered = false;
    bool m_isImage = false;
    bool m_pinned = false;
    std::string m_imageSource;
    const ClipboardThumbnailer::Thumbnail* m_thumbnail = nullptr;
    bool m_thumbnailApplied = false;
  };

} // namespace

class ClipboardListAdapter final : public VirtualGridAdapter {
public:
  ClipboardListAdapter(float scale, ClipboardService* clipboard, std::optional<ColorSpec> listItemBackground)
      : m_scale(scale), m_clipboard(clipboard), m_listItemBackground(listItemBackground) {}

  void setRenderer(Renderer* renderer) { m_renderer = renderer; }
  void setFilteredIndices(const std::vector<std::size_t>* indices) { m_filteredIndices = indices; }
  void setOnActivate(std::function<void(std::size_t)> callback) { m_onActivate = std::move(callback); }

  std::size_t itemCount() const override { return m_filteredIndices == nullptr ? 0 : m_filteredIndices->size(); }

  [[nodiscard]] std::unique_ptr<Node> createTile() override {
    return std::make_unique<ClipboardListRow>(m_scale, m_listItemBackground);
  }

  void bindTile(Node& tile, std::size_t index, bool selected, bool hovered) override {
    if (m_renderer == nullptr
        || m_clipboard == nullptr
        || m_filteredIndices == nullptr
        || index >= m_filteredIndices->size()) {
      return;
    }
    const std::size_t historyIndex = (*m_filteredIndices)[index];
    const auto& history = m_clipboard->history();
    if (historyIndex >= history.size()) {
      return;
    }
    auto* row = static_cast<ClipboardListRow*>(&tile);
    std::string imageSource;
    const ClipboardThumbnailer::Thumbnail* thumbnail = nullptr;
    if (history[historyIndex].isImage()) {
      // Thumbnails are applied as raw pixels, so size them for the output's buffer scale.
      const float renderScale = m_renderer->renderScale() > 0.0F ? m_renderer->renderScale() : 1.0F;
      const int targetPx = static_cast<int>(std::ceil(kListThumbSize * m_scale * renderScale));
      if (const auto lookup = m_clipboard->imageThumbnail(historyIndex, targetPx); lookup.supported) {
        thumbnail = lookup.thumbnail;
      } else {
        imageSource = m_clipboard->imageDataUri(historyIndex).value_or("");
      }
    }
    row->bind(
        *m_renderer, history[historyIndex], row->width(), row->height(), selected, hovered && !selected,
        std::move(imageSource), thumbnail
    );
  }

  void onActivate(std::size_t index) override {
    if (m_onActivate) {
      m_onActivate(index);
    }
  }

private:
  float m_scale = 1.0F;
  ClipboardService* m_clipboard = nullptr;
  std::optional<ColorSpec> m_listItemBackground;
  Renderer* m_renderer = nullptr;
  const std::vector<std::size_t>* m_filteredIndices = nullptr;
  std::function<void(std::size_t)> m_onActivate;
};

ClipboardPanel::ClipboardPanel(ClipboardService* clipboard, ConfigService* config, AsyncTextureCache* asyncTextures)
    : m_clipboard(clipboard), m_config(config), m_asyncTextures(asyncTextures) {
  if (m_clipboard != nullptr) {
    m_clipboard->setThumbnailReadyCallback([this] {
      if (m_listGrid != nullptr) {
        m_listGrid->notifyDataChanged();
        PanelManager::instance().refresh();
      }
    });
  }
}

ClipboardPanel::~ClipboardPanel() {
  if (m_clipboard != nullptr) {
    m_clipboard->setThumbnailReadyCallback({});
  }
}

PanelPlacement ClipboardPanel::panelPlacement() const noexcept {
  return m_config != nullptr ? m_config->config().shell.panel.clipboardPlacement : PanelPlacement::Floating;
}

void ClipboardPanel::setActivateCallback(std::function<void(const ClipboardEntry&)> callback) {
  m_activateCallback = std::move(callback);
}

float ClipboardPanel::preferredWidth() const { return scaled(ControlCenterConfig::kDefaultWidth); }

float ClipboardPanel::preferredHeight() const { return scaled(Style::controlHeightLg * 12); }

float ClipboardPanel::measureContentHeight(Renderer& renderer, float) {
  // Keep the search field stationary while filtering. Only changes to history resize the panel.
  const std::size_t count = m_clipboard ? m_clipboard->history().size() : 0;
  if (!count) {
    return scaled(6 * Style::controlHeightLg - 2 * Style::panelPadding);
  }
  const auto rows = static_cast<float>(std::clamp<std::size_t>(count, 5, 10));
  const float chrome = m_rootLayout->height() - (m_content->visible() ? m_content->height() : m_emptyState->height());
  return chrome + rows * listRowHeight(renderer, contentScale()) + (rows - 1) * scaled(Style::spaceXs);
}

void ClipboardPanel::create() {
  const float scale = contentScale();
  auto rootLayout = ui::column({
      .out = &m_rootLayout,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
  });
  auto search = ui::row(
      {.out = &m_search,
       .align = FlexAlign::Center,
       .gap = Style::spaceSm * scale,
       .paddingH = Style::spaceMd * scale,
       .fill = colorSpecFromRole(ColorRole::SurfaceContainer, panelCardOpacity()),
       .styleRadius = Style::radiusMd,
       .styleRadiusScale = scale,
       .flexGrow = 2.5F},
      ui::glyph(
          {.glyph = "search",
           .glyphSize = Style::baseGlyphSize * scale,
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
      ),
      ui::input({
          .out = &m_filterInput,
          .placeholder = i18n::tr("clipboard.filter-placeholder"),
          .fontSize = Style::fontSizeBody * scale,
          .controlHeight = Style::controlHeight * scale,
          .horizontalPadding = 0,
          .clearButtonEnabled = true,
          .frameVisible = false,
          .flexGrow = 1.0F,
          .onChange = [this](const std::string& text) { onFilterChanged(text); },
          .onSubmit = [this](const std::string&) { activateSelected(); },
          .onKeyEvent = [this](std::uint32_t sym, std::uint32_t modifiers) { return handleKeyEvent(sym, modifiers); },
      })
  );
  // Equal side columns keep search centered even when the history is empty.
  rootLayout->addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceMd * scale},
          ui::row(
              {.align = FlexAlign::Center, .flexGrow = 1.0F},
              ui::label(
                  {.text = i18n::tr("clipboard.title"),
                   .fontSize = Style::fontSizeHeader * scale,
                   .fontWeight = FontWeight::Bold,
                   .color = colorSpecFromRole(ColorRole::OnSurface),
                   .maxLines = 1}
              )
          ),
          std::move(search),
          ui::row(
              {.align = FlexAlign::Center, .justify = FlexJustify::End, .flexGrow = 1.0F},
              actionButton(scale, &m_clearHistoryButton, "trash", i18n::tr("clipboard.actions.clear-history"), [this] {
                requestClearUnpinnedHistory();
              })
          )
      )
  );
  rootLayout->addChild(ui::separator({}));

  const auto cancel = [this] {
    resetClearConfirmation();
    resetDeleteConfirmation();
    updateListState();
    updatePreviewActions();
    PanelManager::instance().refresh();
  };
  auto confirmButton =
      [scale](std::string text, ButtonVariant variant, std::function<void()> action, Button** out = nullptr) {
        return ui::button(
            {.out = out,
             .text = std::move(text),
             .fontSize = Style::fontSizeBody * scale,
             .controlHeight = Style::controlHeightSm * scale,
             .variant = variant,
             .paddingV = 0,
             .paddingH = Style::spaceSm * scale,
             .styleRadius = Style::radiusMd,
             .styleRadiusScale = scale,
             .onClick = std::move(action)}
        );
      };
  rootLayout->addChild(confirmation(
      scale, &m_clearConfirmPanel, i18n::tr("clipboard.confirm.clear-title"), i18n::tr("clipboard.confirm.clear-desc"),
      &m_clearConfirmDesc,
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceXs * scale},
          confirmButton(i18n::tr("common.actions.cancel"), ButtonVariant::Ghost, cancel),
          confirmButton(
              i18n::tr("clipboard.actions.keep-pinned"), ButtonVariant::Ghost, [this] { clearUnpinnedHistory(); },
              &m_clearKeepPinnedButton
          ),
          confirmButton(i18n::tr("clipboard.actions.clear-all"), ButtonVariant::Destructive, [this] {
            clearAllHistory();
          })
      )
  ));
  rootLayout->addChild(confirmation(
      scale, &m_deleteConfirmPanel, i18n::tr("clipboard.confirm.delete-title"),
      i18n::tr("clipboard.confirm.delete-desc"), nullptr,
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceXs * scale},
          confirmButton(i18n::tr("common.actions.cancel"), ButtonVariant::Ghost, cancel),
          confirmButton(i18n::tr("clipboard.actions.delete-item"), ButtonVariant::Destructive, [this] {
            deleteSelectedEntry();
          })
      )
  ));

  rootLayout->addChild(
      ui::column(
          {.out = &m_emptyState,
           .align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .gap = Style::spaceSm * scale,
           .flexGrow = 1.0F,
           .visible = false},
          ui::glyph(
              {.out = &m_emptyGlyph,
               .glyphSize = Style::controlHeightLg * scale,
               .color = colorSpecFromRole(ColorRole::Primary)}
          ),
          ui::label(
              {.out = &m_emptyTitle,
               .fontSize = Style::fontSizeTitle * scale,
               .fontWeight = FontWeight::SemiBold,
               .color = colorSpecFromRole(ColorRole::OnSurface)}
          ),
          ui::label(
              {.out = &m_emptyMessage,
               .fontSize = Style::fontSizeBody * scale,
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
          )
      )
  );

  auto contentRow = ui::row({
      .out = &m_content,
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
      .flexGrow = 1.0F,
  });

  const bool listItemBackground = m_config != nullptr && m_config->config().shell.panel.listItemBackground;
  m_listAdapter = std::make_unique<ClipboardListAdapter>(
      scale, m_clipboard,
      listItemBackground ? std::optional(colorSpecFromRole(ColorRole::SurfaceContainer, panelCardOpacity()))
                         : std::nullopt
  );
  m_listAdapter->setFilteredIndices(&m_filteredIndices);
  m_listAdapter->setOnActivate([this](std::size_t index) {
    if (m_selectedIndex == index) {
      activateSelected();
      return;
    }
    selectIndex(index);
  });

  contentRow->addChild(
      ui::virtualGridView({
          .out = &m_listGrid,
          .contentScale = scale,
          .columns = 1,
          .cellHeight = Style::controlHeightLg * scale,
          .squareCells = false,
          .columnGap = 0.0F,
          .rowGap = Style::spaceXs * scale,
          .overscanRows = kListOverscanRows,
          .itemCursorShape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
          .scrollbarVisible = true,
          .adapter = m_listAdapter.get(),
          .flexGrow = 3.0F,
      })
  );

  contentRow->addChild(ui::separator({}));

  auto preview = ui::column({
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
      .flexGrow = 4.0F,
  });
  preview->addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
          ui::label(
              {.out = &m_previewTitle,
               .fontSize = Style::fontSizeTitle * scale,
               .fontWeight = FontWeight::SemiBold,
               .color = colorSpecFromRole(ColorRole::Primary),
               .maxLines = 1}
          ),
          ui::spacer(),
          ui::label(
              {.out = &m_previewMeta,
               .fontSize = Style::fontSizeCaption * scale,
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 1}
          )
      )
  );

  auto previewScroll = ui::scrollView({
      .out = &m_previewScrollView,
      .contentScale = scale,
      .scrollbarVisible = true,
      .viewportPaddingH = 0,
      .viewportPaddingV = 0,
      .flexGrow = 1.0F,
      .configure = [](ScrollView& scroll) {
        scroll.clearFill();
        scroll.clearBorder();
      },
  });
  m_previewContent = previewScroll->content();
  m_previewContent->setDirection(FlexDirection::Vertical);
  m_previewContent->setAlign(FlexAlign::Start);
  m_previewContent->setGap(Style::spaceSm * scale);
  preview->addChild(std::move(previewScroll));
  preview->addChild(ui::separator({}));
  preview->addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceXs * scale},
          actionButton(
              scale, &m_pinButton, "pinned", i18n::tr("clipboard.actions.pin"), [this] { togglePinSelected(); }, true
          ),
          actionButton(
              scale, &m_imageActionButton, "photo-edit", i18n::tr("clipboard.actions.image-action"),
              [this] { runImageAction(); }, true
          ),
          actionButton(
              scale, &m_deleteEntryButton, "trash", i18n::tr("clipboard.actions.delete-item"),
              [this] { requestDeleteSelectedEntry(); }, true
          ),
          ui::spacer(),
          actionButton(scale, nullptr, "copy", i18n::tr("clipboard.actions.copy"), [this] { activateSelected(false); }),
          actionButton(scale, &m_pasteButton, "clipboard-check", i18n::tr("clipboard.actions.paste"), [this] {
            activateSelected();
          })
      )
  );

  contentRow->addChild(std::move(preview));
  rootLayout->addChild(std::move(contentRow));

  setRoot(std::move(rootLayout));
  if (m_animations != nullptr) {
    root()->setAnimationManager(m_animations);
  }

  schedulePreviewPayloadRefresh(false);
}

void ClipboardPanel::doLayout(Renderer& renderer, float width, float height) {
  if (!m_rootLayout) {
    return;
  }
  m_lastWidth = width;
  m_lastHeight = height;

  if (m_listAdapter != nullptr) {
    m_listAdapter->setRenderer(&renderer);
  }

  m_listGrid->setCellHeight(listRowHeight(renderer, contentScale()));

  m_rootLayout->setSize(width, height);
  m_rootLayout->layout(renderer);

  bool relayoutNeeded = false;
  const float previewScrollH = m_previewScrollView->height();
  if (m_lastPreviewWidth != m_previewScrollView->contentViewportWidth() || m_lastPreviewHeight != previewScrollH) {
    rebuildPreview(renderer, m_previewScrollView->contentViewportWidth(), previewScrollH);
    relayoutNeeded = true;
  }

  if (relayoutNeeded) {
    m_rootLayout->layout(renderer);
  }

  if (m_pendingScrollToSelected) {
    scrollToSelected();
    m_pendingScrollToSelected = false;
  }
}

void ClipboardPanel::doUpdate(Renderer& renderer) {
  updatePreviewActions();

  if (m_clipboard == nullptr || m_lastWidth <= 0.0F) {
    return;
  }

  if (m_lastChangeSerial != m_clipboard->changeSerial()) {
    // The history moved underneath us (an IPC clear, another app's copy, a trim). A pending
    // confirmation was armed against contents that are no longer on screen.
    resetClearConfirmation();
    resetDeleteConfirmation();
    applyFilter();
    if (m_filteredIndices.empty()) {
      m_selectedIndex = 0;
    } else if (m_selectedIndex >= m_filteredIndices.size()) {
      m_selectedIndex = m_filteredIndices.size() - 1;
    }

    m_lastChangeSerial = m_clipboard->changeSerial();
    updateListState();
    if (m_listGrid != nullptr) {
      m_listGrid->notifyDataChanged();
      m_listGrid->setSelectedIndex(
          m_filteredIndices.empty() ? std::nullopt : std::optional<std::size_t>(m_selectedIndex)
      );
    }

    schedulePreviewPayloadRefresh(false);
    const float previewWidth =
        m_previewScrollView != nullptr ? m_previewScrollView->contentViewportWidth() : m_lastWidth;
    const float previewHeight = m_previewScrollView != nullptr ? m_previewScrollView->height() : m_lastHeight;
    rebuildPreview(renderer, previewWidth, previewHeight);
  }
}

void ClipboardPanel::onOpen(std::string_view /*context*/) {
  m_selectedIndex = 0;
  m_previewPayloadIndex = static_cast<std::size_t>(-1);
  m_pendingPreviewPayloadIndex = static_cast<std::size_t>(-1);
  m_previewPayloadDebounceTimer.stop();
  m_lastPreviewWidth = -1.0F;
  m_lastPreviewHeight = -1.0F;
  m_pendingScrollToSelected = false;
  m_filterQuery.clear();
  m_pendingFilterQuery.clear();
  m_filterDebounceTimer.stop();
  if (m_filterInput != nullptr) {
    m_filterInput->setValue("");
  }
  applyFilter();
  updateListState();
  if (m_listGrid != nullptr) {
    m_listGrid->notifyDataChanged();
    m_listGrid->setSelectedIndex(
        m_filteredIndices.empty() ? std::nullopt : std::optional<std::size_t>(m_selectedIndex)
    );
    m_listGrid->scrollView().setScrollOffset(0.0F);
  }
  m_lastChangeSerial = m_clipboard != nullptr ? m_clipboard->changeSerial() : 0;
  schedulePreviewPayloadRefresh(false);
}

void ClipboardPanel::onClose() {
  resetDeleteConfirmation();
  resetClearConfirmation();
  if (m_listGrid != nullptr) {
    m_listGrid->setAdapter(nullptr);
  }
  m_listAdapter.reset();
  m_rootLayout = nullptr;
  m_search = nullptr;
  m_content = nullptr;
  m_clearHistoryButton = nullptr;
  m_clearKeepPinnedButton = nullptr;
  m_clearConfirmPanel = nullptr;
  m_clearConfirmDesc = nullptr;
  m_filterInput = nullptr;
  m_listGrid = nullptr;
  m_emptyState = nullptr;
  m_emptyGlyph = nullptr;
  m_emptyTitle = nullptr;
  m_emptyMessage = nullptr;
  m_filteredIndices.clear();
  m_previewTitle = nullptr;
  m_previewMeta = nullptr;
  m_imageActionButton = nullptr;
  m_pinButton = nullptr;
  m_pasteButton = nullptr;
  m_deleteEntryButton = nullptr;
  m_deleteConfirmPanel = nullptr;
  m_previewScrollView = nullptr;
  m_previewContent = nullptr;
  m_previewImage = nullptr;
  m_previewPlaceholder = nullptr;
  m_previewPayloadDebounceTimer.stop();
  m_filterDebounceTimer.stop();
  m_pendingFilterQuery.clear();
  m_filterQuery.clear();
  clearReleasedRoot();
  m_lastWidth = 0.0F;
  m_lastHeight = 0.0F;
  m_pendingScrollToSelected = false;

  if (m_clipboard != nullptr) {
    m_clipboard->evictAllPayloads();
  }
  if (m_asyncTextures != nullptr) {
    DeferredCall::callLater([asyncTextures = m_asyncTextures] { asyncTextures->trimUnused(0); });
  }
}

InputArea* ClipboardPanel::initialFocusArea() const {
  return m_filterInput != nullptr ? m_filterInput->inputArea() : nullptr;
}

bool ClipboardPanel::handleGlobalKey(
    std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit, bool /*repeat*/
) {
  if (!pressed || preedit) {
    return false;
  }

  auto& dispatcher = PanelManager::instance().inputDispatcher();
  InputArea* focused = dispatcher.focusedArea();
  if (focused != nullptr && !isDescendantOf(focused, m_listGrid)) {
    return false;
  }

  return handleKeyEvent(sym, modifiers);
}

void ClipboardPanel::onPanelCardOpacityChanged(float opacity) {
  if (m_search) {
    m_search->setFill(colorSpecFromRole(ColorRole::SurfaceContainer, opacity));
  }
}

void ClipboardPanel::schedulePreviewPayloadRefresh(bool debounced) {
  const std::size_t historyIndex = selectedHistoryIndex();
  if (m_previewScrollView && historyIndex != m_previewPayloadIndex) {
    m_previewScrollView->setScrollOffset(0.0F);
  }
  if (m_clipboard == nullptr || historyIndex == static_cast<std::size_t>(-1)) {
    m_previewPayloadDebounceTimer.stop();
    m_previewPayloadIndex = static_cast<std::size_t>(-1);
    m_pendingPreviewPayloadIndex = static_cast<std::size_t>(-1);
    m_lastPreviewWidth = -1.0F;
    m_lastPreviewHeight = -1.0F;
    return;
  }

  if (!debounced || historyIndex == m_previewPayloadIndex) {
    m_previewPayloadDebounceTimer.stop();
    m_previewPayloadIndex = historyIndex;
    m_pendingPreviewPayloadIndex = static_cast<std::size_t>(-1);
    m_lastPreviewWidth = -1.0F;
    m_lastPreviewHeight = -1.0F;
    return;
  }

  m_pendingPreviewPayloadIndex = historyIndex;
  m_lastPreviewWidth = -1.0F;
  m_lastPreviewHeight = -1.0F;
  m_previewPayloadDebounceTimer.start(kPreviewPayloadDebounceInterval, [this] {
    if (m_pendingPreviewPayloadIndex == static_cast<std::size_t>(-1)) {
      return;
    }
    m_previewPayloadIndex = m_pendingPreviewPayloadIndex;
    m_pendingPreviewPayloadIndex = static_cast<std::size_t>(-1);
    m_lastPreviewWidth = -1.0F;
    m_lastPreviewHeight = -1.0F;
    PanelManager::instance().refresh();
  });
}

void ClipboardPanel::updateListState() {
  static const std::deque<ClipboardEntry> emptyHistory;
  const auto& history = m_clipboard ? m_clipboard->history() : emptyHistory;
  const bool empty = history.empty() || m_filteredIndices.empty();
  const bool hasHistory = !history.empty();
  const bool hasPinned = std::ranges::any_of(history, [](const ClipboardEntry& entry) { return entry.pinned; });
  const bool hasUnpinned = std::ranges::any_of(history, [](const ClipboardEntry& entry) { return !entry.pinned; });
  const bool showKeepPinnedChoice = hasPinned && hasUnpinned;
  if (!hasHistory) {
    resetClearConfirmation();
  }

  if (m_clearHistoryButton != nullptr) {
    m_clearHistoryButton->setVisible(hasHistory);
    m_clearHistoryButton->setParticipatesInLayout(hasHistory);
    m_clearHistoryButton->setSelected(m_clearConfirm);
  }
  if (m_clearConfirmPanel != nullptr) {
    m_clearConfirmPanel->setVisible(hasHistory && m_clearConfirm);
  }
  if (m_clearKeepPinnedButton != nullptr) {
    const bool showKeepPinned = showKeepPinnedChoice && m_clearConfirm;
    m_clearKeepPinnedButton->setVisible(showKeepPinned);
    m_clearKeepPinnedButton->setParticipatesInLayout(showKeepPinned);
    m_clearKeepPinnedButton->setEnabled(hasUnpinned);
  }
  if (m_clearConfirmDesc != nullptr) {
    if (!hasPinned) {
      m_clearConfirmDesc->setText(i18n::tr("clipboard.confirm.clear-desc-no-pinned"));
    } else if (!hasUnpinned) {
      m_clearConfirmDesc->setText(i18n::tr("clipboard.confirm.clear-desc-all-pinned"));
    } else {
      m_clearConfirmDesc->setText(i18n::tr("clipboard.confirm.clear-desc"));
    }
  }

  if (m_content) {
    m_content->setVisible(!empty);
    m_emptyState->setVisible(empty);
    if (empty) {
      m_emptyGlyph->setGlyph(hasHistory ? "clipboard-search" : "clipboard");
      m_emptyTitle->setText(
          hasHistory ? i18n::tr("clipboard.empty.no-matches-title") : i18n::tr("clipboard.empty.history-title")
      );
      m_emptyMessage->setText(
          hasHistory ? i18n::tr("clipboard.empty.no-matches-message") : i18n::tr("clipboard.empty.history-message")
      );
    }
  }
}

void ClipboardPanel::updatePreviewActions() {
  bool hasSelection = false;
  bool showImageAction = false;
  bool pinned = false;
  bool deleteConfirmActive = false;

  if (m_clipboard != nullptr) {
    const std::size_t historyIndex = selectedHistoryIndex();
    const auto& history = m_clipboard->history();
    if (historyIndex != static_cast<std::size_t>(-1) && historyIndex < history.size()) {
      hasSelection = true;
      pinned = history[historyIndex].pinned;
      deleteConfirmActive =
          !m_deleteConfirmStorageId.empty() && m_deleteConfirmStorageId == history[historyIndex].storageId;
      showImageAction = m_config != nullptr
          && !StringUtils::trim(m_config->config().shell.clipboardImageActionCommand).empty()
          && history[historyIndex].isImage();
    }
  }

  if (!m_content) {
    return;
  }
  m_pasteButton->setVisible(
      hasSelection && m_config && m_config->config().shell.clipboardAutoPaste != ClipboardAutoPasteMode::Off
  );
  m_deleteEntryButton->setSelected(deleteConfirmActive);
  m_deleteConfirmPanel->setVisible(deleteConfirmActive);
  m_imageActionButton->setVisible(showImageAction);
  m_pinButton->setGlyph(pinned ? "pinned-off" : "pinned");
  m_pinButton->setTooltip(pinned ? i18n::tr("clipboard.actions.unpin") : i18n::tr("clipboard.actions.pin"));
  m_pinButton->setSelected(pinned);
}

void ClipboardPanel::rebuildPreview(Renderer& renderer, float width, float height) {
  uiAssertNotRendering("ClipboardPanel::rebuildPreview");
  if (m_previewContent == nullptr || m_previewTitle == nullptr || m_previewMeta == nullptr) {
    return;
  }

  updatePreviewActions();

  while (!m_previewContent->children().empty()) {
    m_previewContent->removeChild(m_previewContent->children().front().get());
  }
  m_previewImage = nullptr;
  m_previewPlaceholder = nullptr;

  m_lastPreviewWidth = width;
  m_lastPreviewHeight = height;
  const std::size_t historyIndex = selectedHistoryIndex();
  if (!m_clipboard || historyIndex >= m_clipboard->history().size() || width <= 0 || height <= 0) {
    return;
  }

  const auto& entry = m_clipboard->history()[historyIndex];
  Color previewColor;
  const bool isColor = !entry.isImage() && tryParseCssColor(entry.textPreview, previewColor);
  m_previewTitle->setText(previewTitle(entry, isColor));
  m_previewMeta->setText(formatPreviewMeta(entry));

  if (m_previewPayloadIndex != historyIndex) {
    m_previewContent->addChild(
        ui::label({
            .text = i18n::tr("clipboard.preview.loading"),
            .fontSize = scaled(Style::fontSizeBody),
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .maxWidth = width,
        })
    );
    return;
  }

  if (entry.isImage()) {
    const float scale = contentScale();
    const float imageHeight = height;
    // The image stays hidden until a texture arrives. Formats the decoder cannot handle (for
    // example HEIC/AVIF without libheif) never produce one, so the placeholder glyph remains and
    // the entry is still listed and pasteable.
    auto image = ui::image({
        .fit = ImageFit::Contain,
        .width = width,
        .height = imageHeight,
        .visible = false,
        .participatesInLayout = false,
    });
    m_previewImage = image.get();
    auto placeholder = ui::glyph({
        .out = &m_previewPlaceholder,
        .glyph = "photo",
        .glyphSize = kPreviewPlaceholderGlyphSize * scale,
        .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        .width = width,
        .height = imageHeight,
    });
    const auto showLoadedImage = [this] {
      if (m_previewImage == nullptr || !m_previewImage->hasImage()) {
        return false;
      }
      m_previewImage->setVisible(true);
      m_previewImage->setParticipatesInLayout(true);
      if (m_previewPlaceholder != nullptr) {
        m_previewPlaceholder->setVisible(false);
        m_previewPlaceholder->setParticipatesInLayout(false);
      }
      return true;
    };
    const int previewTargetSize = static_cast<int>(std::ceil(std::max(width, imageHeight)));
    image->setAsyncReadyCallback([this, historyIndex, showLoadedImage] {
      if (m_clipboard == nullptr
          || m_previewMeta == nullptr
          || m_previewImage == nullptr
          || selectedHistoryIndex() != historyIndex) {
        return;
      }
      const auto& currentHistory = m_clipboard->history();
      if (historyIndex >= currentHistory.size() || !showLoadedImage()) {
        return;
      }
      m_previewMeta->setText(
          formatPreviewMeta(currentHistory[historyIndex], m_previewImage->sourceWidth(), m_previewImage->sourceHeight())
      );
      PanelManager::instance().refresh();
    });
    if (const auto imageSource = m_clipboard->imageDataUri(historyIndex)) {
      image->setSourceFile(renderer, *imageSource, {.targetSize = previewTargetSize});
      if (showLoadedImage()) {
        m_previewMeta->setText(formatPreviewMeta(entry, image->sourceWidth(), image->sourceHeight()));
      }
    }
    m_previewContent->addChild(std::move(image));
    m_previewContent->addChild(std::move(placeholder));
  } else {
    if (isColor) {
      const float scale = contentScale();
      const float swatchH = std::max(Style::controlHeightLg * scale, height - Style::controlHeight * scale);
      m_previewContent->addChild(
          ui::box({
              .fill = fixedColorSpec(previewColor),
              .styleRadius = Style::radiusMd,
              .styleRadiusScale = scale,
              .width = width,
              .height = swatchH,
          })
      );
    }

    m_clipboard->ensureEntryLoaded(historyIndex);
    const auto& loadedEntry = m_clipboard->history()[historyIndex];
    constexpr std::size_t kMaxPreviewChars = 8000;
    constexpr int kMaxPreviewLines = 200;

    std::string text(loadedEntry.data.begin(), loadedEntry.data.end());
    const bool truncated = text.size() > kMaxPreviewChars;
    if (truncated) {
      text.resize(kMaxPreviewChars);
    }

    // Expand tabs to 4 spaces once up front; Pango's natural wrapping then
    // handles everything else: newlines become paragraph breaks, each
    // paragraph's leading whitespace stays on its first line, continuations
    // have no indent, and the whole layout ellipsizes at kMaxPreviewLines.
    std::string expanded;
    expanded.reserve(text.size());
    for (char ch : text) {
      if (ch == '\t') {
        expanded.append("    ");
      } else {
        expanded.push_back(ch);
      }
    }

    if (expanded.empty()) {
      m_previewContent->addChild(
          ui::label({
              .text = i18n::tr("clipboard.preview.empty-text-payload"),
              .fontSize = scaled(Style::fontSizeBody),
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );
    } else {
      m_previewContent->addChild(
          ui::label({
              .text = expanded,
              .fontSize = scaled(Style::fontSizeBody),
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .maxWidth = width,
              .maxLines = kMaxPreviewLines,
          })
      );
      if (truncated) {
        m_previewContent->addChild(
            ui::label({
                .text = i18n::tr("clipboard.preview.truncated"),
                .fontSize = scaled(Style::fontSizeCaption),
                .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            })
        );
      }
    }
  }

  m_previewContent->layout(renderer);
}

std::size_t ClipboardPanel::selectedHistoryIndex() const {
  if (m_selectedIndex >= m_filteredIndices.size()) {
    return static_cast<std::size_t>(-1);
  }
  return m_filteredIndices[m_selectedIndex];
}

void ClipboardPanel::applyFilter() {
  m_filteredIndices.clear();
  if (m_clipboard == nullptr) {
    return;
  }
  const auto& history = m_clipboard->history();

  // Case-insensitive substring match on the entry title.
  std::string needle;
  needle.reserve(m_filterQuery.size());
  for (char ch : m_filterQuery) {
    needle.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
  }

  m_filteredIndices.reserve(history.size());
  for (std::size_t i = 0; i < history.size(); ++i) {
    if (needle.empty()) {
      m_filteredIndices.push_back(i);
      continue;
    }
    std::string haystack = entryTitle(history[i]);
    for (char& ch : haystack) {
      ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    if (haystack.contains(needle)) {
      m_filteredIndices.push_back(i);
    }
  }
}

void ClipboardPanel::onFilterChanged(const std::string& text) {
  if (text == m_pendingFilterQuery && text == m_filterQuery) {
    return;
  }
  m_pendingFilterQuery = text;

  auto commit = [this] {
    if (m_pendingFilterQuery == m_filterQuery) {
      return;
    }
    resetDeleteConfirmation();
    m_filterQuery = m_pendingFilterQuery;
    applyFilter();
    m_selectedIndex = 0;
    updateListState();
    if (m_listGrid != nullptr) {
      m_listGrid->notifyDataChanged();
      m_listGrid->setSelectedIndex(
          m_filteredIndices.empty() ? std::nullopt : std::optional<std::size_t>(m_selectedIndex)
      );
    }
    schedulePreviewPayloadRefresh(true);
    m_pendingScrollToSelected = true;
    PanelManager::instance().refresh();
  };

  m_filterDebounceTimer.start(kFilterDebounceInterval, commit);
}

void ClipboardPanel::selectIndex(std::size_t index) {
  if (m_clipboard == nullptr || index >= m_filteredIndices.size()) {
    return;
  }
  if (m_selectedIndex == index) {
    return;
  }
  resetDeleteConfirmation();
  m_selectedIndex = index;
  if (m_listGrid != nullptr) {
    m_listGrid->setSelectedIndex(index);
  }
  schedulePreviewPayloadRefresh(true);
  m_pendingScrollToSelected = true;
  PanelManager::instance().refresh();
}

void ClipboardPanel::requestDeleteSelectedEntry() {
  if (m_clipboard == nullptr) {
    return;
  }
  const std::size_t historyIndex = selectedHistoryIndex();
  if (historyIndex == static_cast<std::size_t>(-1)) {
    return;
  }
  const auto& history = m_clipboard->history();
  if (historyIndex >= history.size()) {
    return;
  }
  const auto& entry = history[historyIndex];
  const bool confirmClear = m_config == nullptr || m_config->config().shell.clipboardConfirmClearHistory;
  if (!confirmClear && !entry.pinned) {
    resetClearConfirmation();
    performDeleteSelectedEntry();
    return;
  }

  const std::string storageId = entry.storageId;
  if (m_deleteConfirmStorageId == storageId) {
    resetDeleteConfirmation();
  } else {
    resetClearConfirmation();
    m_deleteConfirmStorageId = storageId;
  }
  updateListState();
  updatePreviewActions();
  PanelManager::instance().refresh();
}

void ClipboardPanel::performDeleteSelectedEntry() {
  if (m_clipboard == nullptr) {
    return;
  }
  const std::size_t historyIndex = selectedHistoryIndex();
  if (historyIndex == static_cast<std::size_t>(-1)) {
    return;
  }
  const auto& history = m_clipboard->history();
  if (historyIndex >= history.size()) {
    return;
  }
  resetDeleteConfirmation();
  resetClearConfirmation();
  const std::size_t filterPos = m_selectedIndex;
  if (!m_clipboard->removeHistoryEntry(historyIndex)) {
    return;
  }
  applyFilter();
  if (m_filteredIndices.empty()) {
    m_selectedIndex = 0;
  } else {
    m_selectedIndex = std::min(filterPos, m_filteredIndices.size() - 1);
  }
  updateListState();
  if (m_listGrid != nullptr) {
    m_listGrid->notifyDataChanged();
    m_listGrid->setSelectedIndex(
        m_filteredIndices.empty() ? std::nullopt : std::optional<std::size_t>(m_selectedIndex)
    );
  }
  schedulePreviewPayloadRefresh(false);
  m_pendingScrollToSelected = true;
  PanelManager::instance().refresh();
}

void ClipboardPanel::deleteSelectedEntry() {
  if (m_clipboard == nullptr) {
    return;
  }
  const std::size_t historyIndex = selectedHistoryIndex();
  if (historyIndex == static_cast<std::size_t>(-1)) {
    return;
  }
  const auto& history = m_clipboard->history();
  if (historyIndex >= history.size()) {
    return;
  }
  if (m_deleteConfirmStorageId != history[historyIndex].storageId) {
    return;
  }
  performDeleteSelectedEntry();
}

void ClipboardPanel::selectByStorageId(const std::string& storageId) {
  applyFilter();

  std::size_t newSelected = 0;
  const auto& history = m_clipboard->history();
  for (std::size_t pos = 0; pos < m_filteredIndices.size(); ++pos) {
    const std::size_t idx = m_filteredIndices[pos];
    if (idx < history.size() && history[idx].storageId == storageId) {
      newSelected = pos;
      break;
    }
  }
  m_selectedIndex = m_filteredIndices.empty() ? 0 : newSelected;

  updateListState();
  if (m_listGrid != nullptr) {
    m_listGrid->notifyDataChanged();
    m_listGrid->setSelectedIndex(
        m_filteredIndices.empty() ? std::nullopt : std::optional<std::size_t>(m_selectedIndex)
    );
  }

  schedulePreviewPayloadRefresh(false);
}

void ClipboardPanel::togglePinSelected() {
  if (m_clipboard == nullptr) {
    return;
  }
  const std::size_t historyIndex = selectedHistoryIndex();
  if (historyIndex == static_cast<std::size_t>(-1)) {
    return;
  }
  const auto& history = m_clipboard->history();
  if (historyIndex >= history.size()) {
    return;
  }

  const std::string storageId = history[historyIndex].storageId;
  const bool nextPinned = !history[historyIndex].pinned;
  if (!m_clipboard->setEntryPinned(historyIndex, nextPinned)) {
    return;
  }

  // The toggled entry moved within the deque; keep it selected by locating it
  // again via its stable storage id.
  selectByStorageId(storageId);

  m_pendingScrollToSelected = true;
  PanelManager::instance().refresh();
}

void ClipboardPanel::requestClearUnpinnedHistory() {
  if (m_clipboard == nullptr) {
    return;
  }

  const auto& history = m_clipboard->history();
  if (history.empty()) {
    resetClearConfirmation();
    updateListState();
    return;
  }

  const bool confirmClear = m_config == nullptr || m_config->config().shell.clipboardConfirmClearHistory;
  if (!confirmClear) {
    resetClearConfirmation();
    resetDeleteConfirmation();
    performClearUnpinnedHistory();
    return;
  }

  if (m_clearConfirm) {
    resetClearConfirmation();
  } else {
    resetDeleteConfirmation();
    m_clearConfirm = true;
  }
  updateListState();
  updatePreviewActions();
  PanelManager::instance().refresh();
}

void ClipboardPanel::performClearUnpinnedHistory() {
  if (m_clipboard == nullptr) {
    return;
  }
  const auto& history = m_clipboard->history();
  const bool hasUnpinned = std::ranges::any_of(history, [](const ClipboardEntry& entry) { return !entry.pinned; });
  if (!hasUnpinned) {
    return;
  }
  resetClearConfirmation();
  resetDeleteConfirmation();
  m_clipboard->clearUnpinnedHistory();
  applyFilter();
  if (m_filteredIndices.empty()) {
    m_selectedIndex = 0;
  } else {
    m_selectedIndex = std::min(m_selectedIndex, m_filteredIndices.size() - 1);
  }
  updateListState();
  if (m_listGrid != nullptr) {
    m_listGrid->notifyDataChanged();
    m_listGrid->setSelectedIndex(
        m_filteredIndices.empty() ? std::nullopt : std::optional<std::size_t>(m_selectedIndex)
    );
  }
  schedulePreviewPayloadRefresh(false);
  m_pendingScrollToSelected = true;
  if (m_clipboard->history().empty()) {
    PanelManager::instance().close();
  } else {
    PanelManager::instance().refresh();
  }
}

void ClipboardPanel::performClearAllHistory() {
  if (m_clipboard == nullptr || m_clipboard->history().empty()) {
    return;
  }
  resetClearConfirmation();
  resetDeleteConfirmation();
  m_clipboard->clearHistory();
  applyFilter();
  m_selectedIndex = 0;
  updateListState();
  if (m_listGrid != nullptr) {
    m_listGrid->notifyDataChanged();
    m_listGrid->setSelectedIndex(std::nullopt);
  }
  schedulePreviewPayloadRefresh(false);
  m_pendingScrollToSelected = false;
  if (m_clipboard->history().empty()) {
    PanelManager::instance().close();
  } else {
    PanelManager::instance().refresh();
  }
}

void ClipboardPanel::clearUnpinnedHistory() {
  if (!m_clearConfirm) {
    return;
  }
  performClearUnpinnedHistory();
}

void ClipboardPanel::clearAllHistory() {
  if (!m_clearConfirm) {
    return;
  }
  performClearAllHistory();
}

void ClipboardPanel::resetDeleteConfirmation() { m_deleteConfirmStorageId.clear(); }

void ClipboardPanel::resetClearConfirmation() { m_clearConfirm = false; }

void ClipboardPanel::runImageAction() {
  if (m_clipboard == nullptr || m_config == nullptr) {
    return;
  }

  const std::string configuredCommand = StringUtils::trim(m_config->config().shell.clipboardImageActionCommand);
  if (configuredCommand.empty()) {
    return;
  }

  const std::size_t historyIndex = selectedHistoryIndex();
  if (historyIndex == static_cast<std::size_t>(-1)) {
    return;
  }

  const auto& history = m_clipboard->history();
  if (historyIndex >= history.size() || !history[historyIndex].isImage()) {
    return;
  }

  const std::optional<std::string> exportedPath = m_clipboard->exportEntryForExternalTool(historyIndex);
  if (!exportedPath.has_value()) {
    kLog.warn("clipboard image action failed: selected image could not be exported");
    return;
  }

  const std::string command = buildImageActionCommand(configuredCommand, *exportedPath);
  if (!process::runAsync(command)) {
    kLog.warn("clipboard image action failed to launch: {}", configuredCommand);
    return;
  }
  PanelManager::instance().close();
}

void ClipboardPanel::activateSelected(bool paste) {
  if (m_clipboard == nullptr) {
    return;
  }
  const std::size_t historyIndex = selectedHistoryIndex();
  if (historyIndex == static_cast<std::size_t>(-1)) {
    return;
  }
  if (!m_clipboard->ensureEntryLoaded(historyIndex)) {
    return;
  }
  const ClipboardEntry entry = m_clipboard->history()[historyIndex];
  // Pinned entries already sit at the top; don't reorder them or jump the
  // selection back to the front when they are actioned; just copy.
  const bool wasPinned = entry.pinned;
  const bool promoted = wasPinned ? false : m_clipboard->promoteEntry(historyIndex);
  const bool copied = m_clipboard->copyEntry(entry);
  if (copied || promoted) {
    if (!wasPinned) {
      selectByStorageId(entry.storageId);
    }
    PanelManager::instance().refresh();
    if (!paste) {
      PanelManager::instance().close();
    } else if (m_activateCallback) {
      m_activateCallback(entry);
    }
  }
}

bool ClipboardPanel::handleKeyEvent(std::uint32_t sym, std::uint32_t modifiers) {
  if (m_clipboard == nullptr || m_filteredIndices.empty()) {
    return false;
  }

  const auto moveSelection = [this](int delta) {
    const int last = static_cast<int>(m_filteredIndices.size() - 1);
    const int next = std::clamp(static_cast<int>(m_selectedIndex) + delta, 0, last);
    selectIndex(static_cast<std::size_t>(next));
  };

  if (KeySymbol::isPageUp(sym)) {
    const int stride = m_listGrid != nullptr ? static_cast<int>(m_listGrid->pageItemStride()) : 1;
    moveSelection(-stride);
    return true;
  }

  if (KeySymbol::isPageDown(sym)) {
    const int stride = m_listGrid != nullptr ? static_cast<int>(m_listGrid->pageItemStride()) : 1;
    moveSelection(stride);
    return true;
  }

  if (KeybindMatcher::matches(KeybindAction::Up, sym, modifiers)) {
    moveSelection(-1);
    return true;
  }

  if (KeybindMatcher::matches(KeybindAction::Down, sym, modifiers)) {
    moveSelection(1);
    return true;
  }

  if (KeybindMatcher::matches(KeybindAction::Validate, sym, modifiers)) {
    activateSelected();
    return true;
  }

  if (KeybindMatcher::matches(KeybindAction::Delete, sym, modifiers)) {
    const std::size_t historyIndex = selectedHistoryIndex();
    const auto& history = m_clipboard->history();
    if (historyIndex < history.size() && m_deleteConfirmStorageId == history[historyIndex].storageId) {
      deleteSelectedEntry();
    } else {
      requestDeleteSelectedEntry();
    }
    return true;
  }

  return false;
}

void ClipboardPanel::scrollToSelected() {
  if (m_listGrid == nullptr || m_selectedIndex >= m_filteredIndices.size()) {
    return;
  }
  m_listGrid->scrollToIndex(m_selectedIndex);
}
