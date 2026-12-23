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
#include "shell/clipboard/clipboard_entry_text.h"
#include "shell/clipboard/clipboard_list_adapter.h"
#include "shell/panel/panel_manager.h"
#include "shell/wayland/clipboard_service.h"
#include "system/process/process.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/split_pane_focus.h"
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

  constexpr float kPreviewPlaceholderGlyphSize = Style::controlHeightLg;
  constexpr float kTextGap = Style::spaceXs * 0.5F;
  // Floor for the fitted height so short or empty history still leaves room for the preview.
  constexpr float kMinContentHeight = Style::controlHeightLg * 8;
  constexpr std::size_t kListOverscanRows = 3;
  constexpr auto kPreviewPayloadDebounceInterval = std::chrono::milliseconds(75);
  constexpr auto kFilterDebounceInterval = std::chrono::milliseconds(120);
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

  std::unique_ptr<Button> actionButton(
      float scale, Button** out, std::string glyph, std::string label, std::function<void()> onClick,
      bool iconOnly = false
  ) {
    ui::ButtonProps props{
        .out = out,
        .glyph = std::move(glyph),
        .font = TextFont{.size = Style::fontSizeBody * scale},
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
                     .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::SemiBold},
                     .color = colorSpecFromRole(ColorRole::OnSurface)}
                ),
                ui::label(
                    {.out = detail,
                     .text = std::move(description),
                     .font = {.size = Style::fontSizeCaption * scale},
                     .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                     .maxLines = 3}
                )
            ),
            std::move(actions)
        ),
        ui::separator({})
    );
  }

} // namespace

ClipboardPanel::ClipboardPanel(
    ClipboardService& clipboard, const ConfigService& config, AsyncTextureCache& asyncTextures
)
    : m_clipboard(clipboard), m_config(config), m_asyncTextures(asyncTextures) {
  m_clipboard.history().setThumbnailReadyCallback([this] {
    if (m_listGrid != nullptr) {
      m_listGrid->notifyDataChanged();
      PanelManager::instance().refresh();
    }
  });
}

ClipboardPanel::~ClipboardPanel() { m_clipboard.history().setThumbnailReadyCallback({}); }

PanelPlacement ClipboardPanel::panelPlacement() const noexcept {
  return m_config.config().shell.panel.clipboardPlacement;
}

void ClipboardPanel::setActivateCallback(std::function<void(const ClipboardEntry&)> callback) {
  m_activateCallback = std::move(callback);
}

float ClipboardPanel::preferredWidth() const { return scaled(760.0F); }

float ClipboardPanel::preferredHeight() const { return scaled(Style::controlHeightLg * 12); }

float ClipboardPanel::measureContentHeight(Renderer& renderer, float) {
  // Keep the search field stationary while filtering. Only changes to history resize the panel.
  const std::size_t count = m_clipboard.history().entries().size();
  if (!count) {
    return scaled(kMinContentHeight);
  }
  const auto rows = static_cast<float>(std::clamp<std::size_t>(count, 5, 10));
  const float chrome = m_rootLayout->height() - (m_content->visible() ? m_content->height() : m_emptyState->height());
  return std::max(
      scaled(kMinContentHeight),
      chrome + rows * clipboardListRowHeight(renderer, contentScale()) + (rows - 1) * scaled(Style::spaceXs)
  );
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
          .font = TextFont{.size = Style::fontSizeBody * scale},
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
                   .font = {.size = Style::fontSizeHeader * scale, .weight = FontWeight::Bold},
                   .color = colorSpecFromRole(ColorRole::OnSurface),
                   .maxLines = 1}
              )
          ),
          std::move(search),
          ui::row(
              {.align = FlexAlign::Center, .justify = FlexJustify::End, .flexGrow = 1.0F},
              actionButton(scale, &m_clearHistoryButton, "trash", i18n::tr("clipboard.actions.clear-history"), [this] {
                requestClearHistory();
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
             .font = TextFont{.size = Style::fontSizeBody * scale},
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
              i18n::tr("clipboard.actions.keep-pinned"), ButtonVariant::Ghost,
              [this] {
                if (m_clearConfirm) {
                  clearHistory(true);
                }
              },
              &m_clearKeepPinnedButton
          ),
          confirmButton(i18n::tr("clipboard.actions.clear-all"), ButtonVariant::Destructive, [this] {
            if (m_clearConfirm) {
              clearHistory(false);
            }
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
               .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold},
               .color = colorSpecFromRole(ColorRole::OnSurface)}
          ),
          ui::label(
              {.out = &m_emptyMessage,
               .font = {.size = Style::fontSizeBody * scale},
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

  const bool listItemBackground = m_config.config().shell.panel.listItemBackground;
  m_listAdapter = std::make_unique<ClipboardListAdapter>(
      scale, m_clipboard.history(), m_filteredIndices,
      listItemBackground ? std::optional(colorSpecFromRole(ColorRole::SurfaceContainer, panelCardOpacity()))
                         : std::nullopt,
      [this](std::size_t index) {
        if (m_selectedIndex == index) {
          activateSelected();
          return;
        }
        selectIndex(index);
      }
  );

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
               .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold},
               .color = colorSpecFromRole(ColorRole::Primary),
               .maxLines = 1}
          ),
          ui::spacer(),
          ui::label(
              {.out = &m_previewMeta,
               .font = {.size = Style::fontSizeCaption * scale},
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
}

void ClipboardPanel::doLayout(Renderer& renderer, float width, float height) {
  m_listAdapter->setRenderer(&renderer);
  m_listGrid->setCellHeight(clipboardListRowHeight(renderer, contentScale()));

  m_rootLayout->setSize(width, height);
  m_rootLayout->layout(renderer);

  if (m_lastPreviewWidth != m_previewScrollView->contentViewportWidth()
      || m_lastPreviewHeight != m_previewScrollView->height()) {
    rebuildPreview(renderer);
    m_rootLayout->layout(renderer);
  }

  if (m_pendingScrollToSelected) {
    if (m_selectedIndex < m_filteredIndices.size()) {
      m_listGrid->scrollToIndex(m_selectedIndex);
    }
    m_pendingScrollToSelected = false;
  }
}

void ClipboardPanel::doUpdate(Renderer& renderer) {
  updatePreviewActions();

  if (m_lastChangeSerial != m_clipboard.history().changeSerial()) {
    // The history moved underneath us (an IPC clear, another app's copy, a trim). A pending
    // confirmation was armed against contents that are no longer on screen.
    resetClearConfirmation();
    resetDeleteConfirmation();
    m_lastChangeSerial = m_clipboard.history().changeSerial();
    applyFilter();
    showEntries(m_selectedIndex);
    rebuildPreview(renderer);
  }
}

void ClipboardPanel::onOpen(std::string_view /*context*/) {
  if (m_rootLayout == nullptr) {
    // Asked again before the surface was configured. The panel opens once its scene exists.
    return;
  }
  m_previewPayloadIndex = static_cast<std::size_t>(-1);
  m_pendingScrollToSelected = false;
  m_filterQuery.clear();
  m_pendingFilterQuery.clear();
  m_filterDebounceTimer.stop();
  m_filterInput->setValue("");
  applyFilter();
  showEntries(0);
  m_listGrid->scrollView().setScrollOffset(0.0F);
  m_lastChangeSerial = m_clipboard.history().changeSerial();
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
  m_pendingScrollToSelected = false;

  m_clipboard.history().evictAllPayloads();
  DeferredCall::callLater([&asyncTextures = m_asyncTextures] { asyncTextures.trimUnused(0); });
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
  if (focused != nullptr && !isNodeInSubtree(focused, m_listGrid)) {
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
  if (historyIndex != m_previewPayloadIndex) {
    m_previewScrollView->setScrollOffset(0.0F);
  }
  if (!debounced || historyIndex == static_cast<std::size_t>(-1) || historyIndex == m_previewPayloadIndex) {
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

void ClipboardPanel::showEntries(std::size_t selected, bool debouncePreview) {
  const std::size_t count = m_filteredIndices.size();
  m_selectedIndex = count == 0 ? 0 : std::min(selected, count - 1);
  updateListState();
  m_listGrid->notifyDataChanged();
  m_listGrid->setSelectedIndex(count == 0 ? std::nullopt : std::optional(m_selectedIndex));
  schedulePreviewPayloadRefresh(debouncePreview);
}

void ClipboardPanel::updateListState() {
  const auto& history = m_clipboard.history().entries();
  const bool empty = m_filteredIndices.empty();
  const bool hasHistory = !history.empty();
  const bool hasPinned = std::ranges::any_of(history, [](const ClipboardEntry& entry) { return entry.pinned; });
  const bool hasUnpinned = std::ranges::any_of(history, [](const ClipboardEntry& entry) { return !entry.pinned; });
  if (!hasHistory) {
    resetClearConfirmation();
  }

  m_clearHistoryButton->setVisible(hasHistory);
  m_clearHistoryButton->setParticipatesInLayout(hasHistory);
  m_clearHistoryButton->setSelected(m_clearConfirm);
  m_clearConfirmPanel->setVisible(m_clearConfirm);
  const bool showKeepPinned = hasPinned && hasUnpinned && m_clearConfirm;
  m_clearKeepPinnedButton->setVisible(showKeepPinned);
  m_clearKeepPinnedButton->setParticipatesInLayout(showKeepPinned);
  if (!hasPinned) {
    m_clearConfirmDesc->setText(i18n::tr("clipboard.confirm.clear-desc-no-pinned"));
  } else if (!hasUnpinned) {
    m_clearConfirmDesc->setText(i18n::tr("clipboard.confirm.clear-desc-all-pinned"));
  } else {
    m_clearConfirmDesc->setText(i18n::tr("clipboard.confirm.clear-desc"));
  }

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

void ClipboardPanel::updatePreviewActions() {
  const ClipboardEntry* entry = selectedEntry();
  const auto& shell = m_config.config().shell;
  const bool pinned = entry != nullptr && entry->pinned;
  const bool deleteConfirmActive = entry != nullptr && m_deleteConfirmStorageId == entry->storageId;
  const bool showImageAction =
      entry != nullptr && entry->isImage() && !StringUtils::isBlank(shell.clipboardImageActionCommand);

  m_pasteButton->setVisible(entry != nullptr && shell.clipboardAutoPaste != ClipboardAutoPasteMode::Off);
  m_deleteEntryButton->setSelected(deleteConfirmActive);
  m_deleteConfirmPanel->setVisible(deleteConfirmActive);
  m_imageActionButton->setVisible(showImageAction);
  m_pinButton->setGlyph(pinned ? "pinned-off" : "pinned");
  m_pinButton->setTooltip(pinned ? i18n::tr("clipboard.actions.unpin") : i18n::tr("clipboard.actions.pin"));
  m_pinButton->setSelected(pinned);
}

void ClipboardPanel::rebuildPreview(Renderer& renderer) {
  uiAssertNotRendering("ClipboardPanel::rebuildPreview");
  const float width = m_previewScrollView->contentViewportWidth();
  const float height = m_previewScrollView->height();

  updatePreviewActions();

  while (!m_previewContent->children().empty()) {
    m_previewContent->removeChild(m_previewContent->children().front().get());
  }
  m_previewImage = nullptr;
  m_previewPlaceholder = nullptr;

  m_lastPreviewWidth = width;
  m_lastPreviewHeight = height;
  const std::size_t historyIndex = selectedHistoryIndex();
  if (historyIndex >= m_clipboard.history().entries().size() || width <= 0 || height <= 0) {
    return;
  }

  const auto& entry = m_clipboard.history().entries()[historyIndex];
  Color previewColor;
  const bool isColor = !entry.isImage() && tryParseCssColor(entry.textPreview, previewColor);
  m_previewTitle->setText(previewTitle(entry, isColor));
  m_previewMeta->setText(formatPreviewMeta(entry));

  if (m_previewPayloadIndex != historyIndex) {
    m_previewContent->addChild(
        ui::label({
            .text = i18n::tr("clipboard.preview.loading"),
            .font = {.size = scaled(Style::fontSizeBody)},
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
      if (m_previewImage == nullptr || selectedHistoryIndex() != historyIndex) {
        return;
      }
      const auto& currentHistory = m_clipboard.history().entries();
      if (historyIndex >= currentHistory.size() || !showLoadedImage()) {
        return;
      }
      m_previewMeta->setText(
          formatPreviewMeta(currentHistory[historyIndex], m_previewImage->sourceWidth(), m_previewImage->sourceHeight())
      );
      PanelManager::instance().refresh();
    });
    if (const auto imageSource = m_clipboard.history().imageDataUri(historyIndex)) {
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

    m_clipboard.history().ensureLoaded(historyIndex);
    const auto& loadedEntry = m_clipboard.history().entries()[historyIndex];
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
              .font = {.size = scaled(Style::fontSizeBody)},
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          })
      );
    } else {
      m_previewContent->addChild(
          ui::label({
              .text = expanded,
              .font = {.size = scaled(Style::fontSizeBody)},
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .maxWidth = width,
              .maxLines = kMaxPreviewLines,
          })
      );
      if (truncated) {
        m_previewContent->addChild(
            ui::label({
                .text = i18n::tr("clipboard.preview.truncated"),
                .font = {.size = scaled(Style::fontSizeCaption)},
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

const ClipboardEntry* ClipboardPanel::selectedEntry() const {
  const std::size_t historyIndex = selectedHistoryIndex();
  const auto& entries = m_clipboard.history().entries();
  // The history can shrink before the next update filters it again.
  return historyIndex < entries.size() ? &entries[historyIndex] : nullptr;
}

void ClipboardPanel::applyFilter() {
  m_filteredIndices.clear();
  const auto& history = m_clipboard.history().entries();

  // Case-insensitive substring match on the entry title.
  std::string needle = m_filterQuery;
  StringUtils::toLowerInPlace(needle);

  m_filteredIndices.reserve(history.size());
  for (std::size_t i = 0; i < history.size(); ++i) {
    if (!needle.empty()) {
      std::string title = clipboard_entry_text::title(history[i]);
      StringUtils::toLowerInPlace(title);
      if (!title.contains(needle)) {
        continue;
      }
    }
    m_filteredIndices.push_back(i);
  }
}

void ClipboardPanel::onFilterChanged(const std::string& text) {
  if (text == m_pendingFilterQuery && text == m_filterQuery) {
    return;
  }
  m_pendingFilterQuery = text;

  m_filterDebounceTimer.start(kFilterDebounceInterval, [this] {
    if (m_pendingFilterQuery == m_filterQuery) {
      return;
    }
    resetDeleteConfirmation();
    m_filterQuery = m_pendingFilterQuery;
    applyFilter();
    showEntries(0, true);
    m_pendingScrollToSelected = true;
    PanelManager::instance().refresh();
  });
}

void ClipboardPanel::selectIndex(std::size_t index) {
  if (index >= m_filteredIndices.size() || m_selectedIndex == index) {
    return;
  }
  resetDeleteConfirmation();
  m_selectedIndex = index;
  m_listGrid->setSelectedIndex(index);
  schedulePreviewPayloadRefresh(true);
  m_pendingScrollToSelected = true;
  PanelManager::instance().refresh();
}

void ClipboardPanel::requestDeleteSelectedEntry() {
  const ClipboardEntry* entry = selectedEntry();
  if (entry == nullptr) {
    return;
  }
  if (!m_config.config().shell.clipboardConfirmClearHistory && !entry->pinned) {
    performDeleteSelectedEntry();
    return;
  }

  if (m_deleteConfirmStorageId == entry->storageId) {
    resetDeleteConfirmation();
  } else {
    resetClearConfirmation();
    m_deleteConfirmStorageId = entry->storageId;
  }
  updateListState();
  updatePreviewActions();
  PanelManager::instance().refresh();
}

void ClipboardPanel::performDeleteSelectedEntry() {
  resetDeleteConfirmation();
  resetClearConfirmation();
  m_clipboard.history().remove(selectedHistoryIndex());
  applyFilter();
  showEntries(m_selectedIndex);
  m_pendingScrollToSelected = true;
  PanelManager::instance().refresh();
}

void ClipboardPanel::deleteSelectedEntry() {
  const ClipboardEntry* entry = selectedEntry();
  if (entry == nullptr || m_deleteConfirmStorageId != entry->storageId) {
    return;
  }
  performDeleteSelectedEntry();
}

void ClipboardPanel::selectByStorageId(const std::string& storageId) {
  applyFilter();
  const auto& entries = m_clipboard.history().entries();
  const auto it =
      std::ranges::find_if(m_filteredIndices, [&](std::size_t index) { return entries[index].storageId == storageId; });
  showEntries(it == m_filteredIndices.end() ? 0 : static_cast<std::size_t>(it - m_filteredIndices.begin()));
}

void ClipboardPanel::togglePinSelected() {
  const ClipboardEntry* entry = selectedEntry();
  if (entry == nullptr) {
    return;
  }

  // again via its stable storage id.
  const std::string storageId = entry->storageId;
  m_clipboard.history().setPinned(selectedHistoryIndex(), !entry->pinned);
  selectByStorageId(storageId);

  m_pendingScrollToSelected = true;
  PanelManager::instance().refresh();
}

void ClipboardPanel::requestClearHistory() {
  if (!m_config.config().shell.clipboardConfirmClearHistory) {
    clearHistory(true);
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

void ClipboardPanel::clearHistory(bool keepPinned) {
  resetClearConfirmation();
  resetDeleteConfirmation();
  const auto& entries = m_clipboard.history().entries();
  if (entries.empty() || (keepPinned && entries.back().pinned)) {
    return;
  }
  if (keepPinned) {
    m_clipboard.history().clearUnpinned();
  } else {
    m_clipboard.history().clear();
  }
  applyFilter();
  showEntries(m_selectedIndex);
  m_pendingScrollToSelected = true;
  if (entries.empty()) {
    PanelManager::instance().close();
  } else {
    PanelManager::instance().refresh();
  }
}

void ClipboardPanel::resetDeleteConfirmation() { m_deleteConfirmStorageId.clear(); }

void ClipboardPanel::resetClearConfirmation() { m_clearConfirm = false; }

void ClipboardPanel::runImageAction() {
  const std::string configuredCommand = StringUtils::trim(m_config.config().shell.clipboardImageActionCommand);
  if (configuredCommand.empty()) {
    return;
  }

  const ClipboardEntry* entry = selectedEntry();
  if (entry == nullptr || !entry->isImage()) {
    return;
  }

  const std::optional<std::string> exportedPath = m_clipboard.history().exportForExternalTool(selectedHistoryIndex());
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
  const std::size_t historyIndex = selectedHistoryIndex();
  if (!m_clipboard.history().ensureLoaded(historyIndex)) {
    return;
  }
  const ClipboardEntry entry = m_clipboard.history().entries()[historyIndex];
  // Pinned entries already sit at the top; don't reorder them or jump the
  // selection back to the front when they are actioned; just copy.
  const bool wasPinned = entry.pinned;
  const bool promoted = wasPinned ? false : m_clipboard.history().promote(historyIndex);
  const bool copied = m_clipboard.copyEntry(entry);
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
  if (m_filteredIndices.empty()) {
    return false;
  }

  const auto moveSelection = [this](int delta) {
    const int last = static_cast<int>(m_filteredIndices.size() - 1);
    const int next = std::clamp(static_cast<int>(m_selectedIndex) + delta, 0, last);
    selectIndex(static_cast<std::size_t>(next));
  };

  if (KeySymbol::isPageUp(sym)) {
    const int stride = static_cast<int>(m_listGrid->pageItemStride());
    moveSelection(-stride);
    return true;
  }

  if (KeySymbol::isPageDown(sym)) {
    const int stride = static_cast<int>(m_listGrid->pageItemStride());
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
    const ClipboardEntry* entry = selectedEntry();
    if (entry != nullptr && m_deleteConfirmStorageId == entry->storageId) {
      performDeleteSelectedEntry();
    } else {
      requestDeleteSelectedEntry();
    }
    return true;
  }

  return false;
}
