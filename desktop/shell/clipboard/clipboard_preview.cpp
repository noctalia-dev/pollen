#include "shell/clipboard/clipboard_preview.h"

#include "config/config_service.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "i18n/i18n.h"
#include "net/url_open.h"
#include "notification/notifications.h"
#include "render/core/color.h"
#include "render/core/renderer.h"
#include "shell/clipboard/clipboard_action_button.h"
#include "shell/clipboard/clipboard_entry_text.h"
#include "shell/clipboard/clipboard_history.h"
#include "shell/panel/panel_manager.h"
#include "system/process/process.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace {

  constexpr float kPlaceholderGlyphSize = Style::controlHeightLg;
  constexpr auto kPayloadDebounceInterval = std::chrono::milliseconds(75);
  constexpr Logger kLog("clipboard");

  std::string buildImageActionCommand(std::string command, std::string_view imagePath) {
    const bool hasPathPlaceholder = command.contains("{path}");
    const bool hasStdinPlaceholder = command.contains("{stdin}");
    const std::string quotedPath = StringUtils::shellQuote(imagePath);

    if (hasPathPlaceholder) {
      command = StringUtils::replaceAll(command, "{path}", quotedPath);
    }
    if (hasStdinPlaceholder) {
      command = StringUtils::replaceAll(command, "{stdin}", "-");
    }

    if (!hasPathPlaceholder || hasStdinPlaceholder) {
      return "cat -- " + quotedPath + " | " + command;
    }
    return command;
  }

  void openImageFailed() { notify::error("Pollen Desktop", i18n::tr("clipboard.open-image-failed"), ""); }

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

  std::string previewTitle(const ClipboardEntry& entry, bool isColor) {
    if (entry.isImage()) {
      return i18n::tr("clipboard.entry.image");
    }
    if (isColor) {
      return i18n::tr("clipboard.preview.color-title");
    }
    return clipboard_entry_text::isLink(entry.textPreview) ? i18n::tr("clipboard.preview.link-title")
                                                           : i18n::tr("clipboard.preview.text-title");
  }

} // namespace

ClipboardPreview::ClipboardPreview(ClipboardHistory& history, const ConfigService& config, Callbacks callbacks)
    : m_history(history), m_config(config), m_callbacks(std::move(callbacks)) {}

std::unique_ptr<Flex> ClipboardPreview::create(float scale) {
  m_scale = scale;
  auto preview = ui::column({
      .align = FlexAlign::Stretch,
      .gap = Style::spaceMd * scale,
      .flexGrow = 4.0F,
  });
  preview->addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm * scale},
          ui::label(
              {.out = &m_title,
               .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold},
               .color = colorSpecFromRole(ColorRole::Primary),
               .maxLines = 1}
          ),
          ui::spacer(),
          ui::label(
              {.out = &m_meta,
               .font = {.size = Style::fontSizeCaption * scale},
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .maxLines = 1}
          )
      )
  );

  auto scroll = ui::scrollView({
      .out = &m_scroll,
      .contentScale = scale,
      .scrollbarVisible = true,
      .viewportPaddingV = 0,
      .flexGrow = 1.0F,
      .configure = [](ScrollView& view) {
        view.clearFill();
        view.clearBorder();
      },
  });
  Flex* content = scroll->content();
  content->setDirection(FlexDirection::Vertical);
  content->setAlign(FlexAlign::Start);
  content->setGap(Style::spaceSm * scale);
  preview->addChild(std::move(scroll));
  preview->addChild(ui::separator({}));
  preview->addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceXs * scale},
          clipboardActionButton(
              scale, &m_pinButton, "pinned", i18n::tr("clipboard.actions.pin"), m_callbacks.togglePin, true
          ),
          clipboardActionButton(
              scale, &m_openImageButton, "external-link", i18n::tr("clipboard.actions.open-image"),
              [this] { openImage(); }, true
          ),
          clipboardActionButton(
              scale, &m_deleteButton, "trash", i18n::tr("clipboard.actions.delete-item"), m_callbacks.requestDelete,
              true
          ),
          ui::spacer(),
          clipboardActionButton(scale, nullptr, "copy", i18n::tr("clipboard.actions.copy"), m_callbacks.copy),
          clipboardActionButton(
              scale, &m_pasteButton, "clipboard-check", i18n::tr("clipboard.actions.paste"), m_callbacks.paste
          )
      )
  );

  return preview;
}

void ClipboardPreview::onClose() {
  m_payloadTimer.stop();
  m_historyIndex.reset();
  m_payloadIndex.reset();
  m_title = nullptr;
  m_meta = nullptr;
  m_scroll = nullptr;
  m_image = nullptr;
  m_placeholder = nullptr;
  m_pinButton = nullptr;
  m_openImageButton = nullptr;
  m_deleteButton = nullptr;
  m_pasteButton = nullptr;
}

const ClipboardEntry* ClipboardPreview::entry() const {
  const auto& entries = m_history.entries();
  // The history can shrink before the panel shows it again.
  return m_historyIndex.has_value() && *m_historyIndex < entries.size() ? &entries[*m_historyIndex] : nullptr;
}

void ClipboardPreview::show(std::optional<std::size_t> historyIndex, bool debounced) {
  m_historyIndex = historyIndex;
  m_builtWidth = -1.0F;
  m_builtHeight = -1.0F;
  if (historyIndex != m_payloadIndex) {
    m_scroll->setScrollOffset(0.0F);
  }
  if (!debounced || !historyIndex.has_value() || historyIndex == m_payloadIndex) {
    m_payloadTimer.stop();
    m_payloadIndex = historyIndex;
    return;
  }

  m_payloadTimer.start(kPayloadDebounceInterval, [this] {
    m_payloadIndex = m_historyIndex;
    m_builtWidth = -1.0F;
    m_builtHeight = -1.0F;
    PanelManager::instance().refresh();
  });
}

void ClipboardPreview::updateActions(bool deleteArmed) {
  const ClipboardEntry* shown = entry();
  const auto& shell = m_config.config().shell;
  const bool pinned = shown != nullptr && shown->pinned;

  m_pasteButton->setVisible(shown != nullptr && shell.clipboardAutoPaste != ClipboardAutoPasteMode::Off);
  m_deleteButton->setSelected(deleteArmed);
  m_openImageButton->setVisible(shown != nullptr && shown->isImage());
  m_pinButton->setGlyph(pinned ? "pinned-off" : "pinned");
  m_pinButton->setTooltip(pinned ? i18n::tr("clipboard.actions.unpin") : i18n::tr("clipboard.actions.pin"));
  m_pinButton->setSelected(pinned);
}

bool ClipboardPreview::needsRebuild() const {
  return m_builtWidth != m_scroll->contentViewportWidth() || m_builtHeight != m_scroll->height();
}

void ClipboardPreview::rebuild(Renderer& renderer) {
  uiAssertNotRendering("ClipboardPreview::rebuild");
  Flex* content = m_scroll->content();
  while (!content->children().empty()) {
    content->removeChild(content->children().front().get());
  }
  m_image = nullptr;
  m_placeholder = nullptr;

  const float width = m_scroll->contentViewportWidth();
  const float height = m_scroll->height();
  m_builtWidth = width;
  m_builtHeight = height;
  const ClipboardEntry* shown = entry();
  if (shown == nullptr || width <= 0 || height <= 0) {
    return;
  }

  Color color;
  const bool isColor = !shown->isImage() && tryParseCssColor(shown->textPreview, color);
  m_title->setText(previewTitle(*shown, isColor));
  m_meta->setText(formatPreviewMeta(*shown));

  if (m_payloadIndex != m_historyIndex) {
    content->addChild(
        ui::label({
            .text = i18n::tr("clipboard.preview.loading"),
            .font = {.size = Style::fontSizeBody * m_scale},
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .maxWidth = width,
        })
    );
    return;
  }

  if (shown->isImage()) {
    addImage(renderer, *shown, width, height);
  } else {
    if (isColor) {
      addColor(color, width, height);
    }
    addText(width);
  }

  content->layout(renderer);
}

bool ClipboardPreview::showLoadedImage() {
  if (!m_image->hasImage()) {
    return false;
  }
  m_image->setVisible(true);
  m_image->setParticipatesInLayout(true);
  m_placeholder->setVisible(false);
  m_placeholder->setParticipatesInLayout(false);
  return true;
}

void ClipboardPreview::addImage(Renderer& renderer, const ClipboardEntry& entry, float width, float height) {
  // The image stays hidden until a texture arrives. Formats the decoder cannot handle (for
  // example HEIC/AVIF without libheif) never produce one, so the placeholder glyph remains and
  // the entry is still listed and pasteable.
  auto image = ui::image({
      .out = &m_image,
      .fit = ImageFit::Contain,
      .width = width,
      .height = height,
      .visible = false,
      .participatesInLayout = false,
  });
  auto placeholder = ui::glyph({
      .out = &m_placeholder,
      .glyph = "photo",
      .glyphSize = kPlaceholderGlyphSize * m_scale,
      .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
      .width = width,
      .height = height,
  });
  const std::size_t historyIndex = *m_historyIndex;
  image->setAsyncReadyCallback([this, historyIndex] {
    if (m_image == nullptr || m_historyIndex != historyIndex) {
      return;
    }
    const ClipboardEntry* shown = this->entry();
    if (shown == nullptr || !showLoadedImage()) {
      return;
    }
    m_meta->setText(formatPreviewMeta(*shown, m_image->sourceWidth(), m_image->sourceHeight()));
    PanelManager::instance().refresh();
  });
  if (const auto imageSource = m_history.imageDataUri(historyIndex)) {
    const int targetSize = static_cast<int>(std::ceil(std::max(width, height)));
    image->setSourceFile(renderer, *imageSource, {.targetSize = targetSize});
    if (showLoadedImage()) {
      m_meta->setText(formatPreviewMeta(entry, image->sourceWidth(), image->sourceHeight()));
    }
  }
  m_scroll->content()->addChild(std::move(image));
  m_scroll->content()->addChild(std::move(placeholder));
}

void ClipboardPreview::addColor(const Color& color, float width, float height) {
  const float swatchH = std::max(Style::controlHeightLg * m_scale, height - Style::controlHeight * m_scale);
  m_scroll->content()->addChild(
      ui::box({
          .fill = fixedColorSpec(color),
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = m_scale,
          .width = width,
          .height = swatchH,
      })
  );
}

void ClipboardPreview::addText(float width) {
  Flex* content = m_scroll->content();
  m_history.ensureLoaded(*m_historyIndex);
  const auto& loadedEntry = m_history.entries()[*m_historyIndex];
  constexpr std::size_t kMaxPreviewBytes = 8000;
  constexpr int kMaxPreviewLines = 200;

  const bool truncated = loadedEntry.data.size() > kMaxPreviewBytes;
  const std::string text = StringUtils::truncateUtf8(
      {reinterpret_cast<const char*>(loadedEntry.data.data()), loadedEntry.data.size()}, kMaxPreviewBytes
  );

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
    content->addChild(
        ui::label({
            .text = i18n::tr("clipboard.preview.empty-text-payload"),
            .font = {.size = Style::fontSizeBody * m_scale},
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        })
    );
  } else {
    content->addChild(
        ui::label({
            .text = expanded,
            .font = {.size = Style::fontSizeBody * m_scale},
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .maxWidth = width,
            .maxLines = kMaxPreviewLines,
        })
    );
    if (truncated) {
      content->addChild(
          ui::label({
              .text = i18n::tr("clipboard.preview.truncated"),
              .font = {.size = Style::fontSizeCaption * m_scale},
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );
    }
  }
}

void ClipboardPreview::openImage() {
  const ClipboardEntry* shown = entry();
  if (shown == nullptr || !shown->isImage()) {
    return;
  }

  const std::optional<std::string> exportedPath = m_history.exportForExternalTool(*m_historyIndex);
  if (!exportedPath.has_value()) {
    openImageFailed();
    return;
  }

  const std::string configuredCommand = StringUtils::trim(m_config.config().shell.clipboardImageActionCommand);
  if (configuredCommand.empty()) {
    const WaylandConnection* wayland = PanelManager::instance().wayland();
    const std::string token = wayland->requestActivationToken(wayland->lastPointerSurface());
    if (!net::openFile(*exportedPath, token, openImageFailed)) {
      openImageFailed();
      return;
    }
    PanelManager::instance().close();
    return;
  }

  const std::string command = buildImageActionCommand(configuredCommand, *exportedPath);
  if (!process::launchApplicationCommand(command)) {
    kLog.warn("clipboard image command failed to launch: {}", configuredCommand);
    openImageFailed();
    return;
  }
  PanelManager::instance().close();
}
