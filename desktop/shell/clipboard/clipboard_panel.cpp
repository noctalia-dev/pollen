#include "shell/clipboard/clipboard_panel.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/input/key_symbols.h"
#include "core/input/keybind_matcher.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "render/core/async_texture_cache.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "shell/clipboard/clipboard_action_button.h"
#include "shell/clipboard/clipboard_list_adapter.h"
#include "shell/panel/panel_manager.h"
#include "shell/wayland/clipboard_service.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/split_pane_focus.h"
#include "ui/style.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace {

  constexpr float kTextGap = Style::spaceXs * 0.5F;
  // Floor for the fitted height so short or empty history still leaves room for the preview.
  constexpr float kMinContentHeight = Style::controlHeightLg * 8;
  constexpr std::size_t kListOverscanRows = 3;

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
    : m_clipboard(clipboard), m_config(config), m_asyncTextures(asyncTextures),
      m_filter(
          clipboard.history(),
          [this] {
            resetDeleteConfirmation();
            showEntries(0, true);
            m_pendingScrollToSelected = true;
            PanelManager::instance().refresh();
          }
      ),
      m_preview(
          clipboard.history(), config,
          {.togglePin = [this] { togglePinSelected(); },
           .requestDelete = [this] { requestDeleteSelectedEntry(); },
           .copy = [this] { activateSelected(false); },
           .paste = [this] { activateSelected(); }}
      ) {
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
          .onChange = [this](const std::string& text) { m_filter.setText(text); },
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
              clipboardActionButton(
                  scale, &m_clearHistoryButton, "trash", i18n::tr("clipboard.actions.clear-history"),
                  [this] { requestClearHistory(); }
              )
          )
      )
  );
  rootLayout->addChild(ui::separator({}));

  const auto cancel = [this] {
    resetClearConfirmation();
    resetDeleteConfirmation();
    updateListState();
    updateActions();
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
      scale, m_clipboard.history(), m_filter.indices(),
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

  contentRow->addChild(m_preview.create(scale));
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

  if (m_preview.needsRebuild()) {
    updateActions();
    m_preview.rebuild(renderer);
    m_rootLayout->layout(renderer);
  }

  if (m_pendingScrollToSelected) {
    if (m_selectedIndex < m_filter.indices().size()) {
      m_listGrid->scrollToIndex(m_selectedIndex);
    }
    m_pendingScrollToSelected = false;
  }
}

void ClipboardPanel::doUpdate(Renderer& renderer) {
  updateActions();

  if (m_lastChangeSerial != m_clipboard.history().changeSerial()) {
    // The history moved underneath us (an IPC clear, another app's copy, a trim). A pending
    // confirmation was armed against contents that are no longer on screen.
    resetClearConfirmation();
    resetDeleteConfirmation();
    m_lastChangeSerial = m_clipboard.history().changeSerial();
    m_filter.refresh();
    showEntries(m_selectedIndex);
    updateActions();
    m_preview.rebuild(renderer);
  }
}

void ClipboardPanel::onOpen(std::string_view /*context*/) {
  if (m_rootLayout == nullptr) {
    // Asked again before the surface was configured. The panel opens once its scene exists.
    return;
  }
  m_preview.show(std::nullopt);
  m_pendingScrollToSelected = false;
  m_filter.reset();
  m_filterInput->setValue("");
  m_filter.refresh();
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
  m_filter.reset();
  m_deleteConfirmPanel = nullptr;
  m_preview.onClose();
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

void ClipboardPanel::showEntries(std::size_t selected, bool debouncePreview) {
  const std::size_t count = m_filter.indices().size();
  m_selectedIndex = count == 0 ? 0 : std::min(selected, count - 1);
  updateListState();
  m_listGrid->notifyDataChanged();
  m_listGrid->setSelectedIndex(count == 0 ? std::nullopt : std::optional(m_selectedIndex));
  m_preview.show(selectedHistoryIndex(), debouncePreview);
}

void ClipboardPanel::updateListState() {
  const auto& history = m_clipboard.history().entries();
  const bool empty = m_filter.indices().empty();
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

std::optional<std::size_t> ClipboardPanel::selectedHistoryIndex() const {
  const auto& indices = m_filter.indices();
  return m_selectedIndex < indices.size() ? std::optional(indices[m_selectedIndex]) : std::nullopt;
}

const ClipboardEntry* ClipboardPanel::selectedEntry() const {
  const std::optional<std::size_t> historyIndex = selectedHistoryIndex();
  const auto& entries = m_clipboard.history().entries();
  // The history can shrink before the next update filters it again.
  return historyIndex.has_value() && *historyIndex < entries.size() ? &entries[*historyIndex] : nullptr;
}

void ClipboardPanel::updateActions() {
  const ClipboardEntry* entry = selectedEntry();
  const bool deleteArmed = entry != nullptr && m_deleteConfirmStorageId == entry->storageId;
  m_deleteConfirmPanel->setVisible(deleteArmed);
  m_preview.updateActions(deleteArmed);
}

void ClipboardPanel::selectIndex(std::size_t index) {
  if (index >= m_filter.indices().size() || m_selectedIndex == index) {
    return;
  }
  resetDeleteConfirmation();
  m_selectedIndex = index;
  m_listGrid->setSelectedIndex(index);
  m_preview.show(selectedHistoryIndex(), true);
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
  updateActions();
  PanelManager::instance().refresh();
}

void ClipboardPanel::performDeleteSelectedEntry() {
  resetDeleteConfirmation();
  resetClearConfirmation();
  m_clipboard.history().remove(*selectedHistoryIndex());
  m_filter.refresh();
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
  m_filter.refresh();
  showEntries(m_filter.positionOf(storageId));
}

void ClipboardPanel::togglePinSelected() {
  const ClipboardEntry* entry = selectedEntry();
  if (entry == nullptr) {
    return;
  }

  // The toggled entry moves within the deque; keep it selected by locating it
  // again via its stable storage id.
  const std::string storageId = entry->storageId;
  m_clipboard.history().setPinned(*selectedHistoryIndex(), !entry->pinned);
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
  updateActions();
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
  m_filter.refresh();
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

void ClipboardPanel::activateSelected(bool paste) {
  const std::optional<std::size_t> historyIndex = selectedHistoryIndex();
  if (!historyIndex.has_value() || !m_clipboard.history().ensureLoaded(*historyIndex)) {
    return;
  }
  const ClipboardEntry entry = m_clipboard.history().entries()[*historyIndex];
  // Pinned entries already sit at the top; don't reorder them or jump the
  // selection back to the front when they are actioned; just copy.
  const bool wasPinned = entry.pinned;
  const bool promoted = wasPinned ? false : m_clipboard.history().promote(*historyIndex);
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
  if (m_filter.indices().empty()) {
    return false;
  }

  const auto moveSelection = [this](int delta) {
    const int last = static_cast<int>(m_filter.indices().size() - 1);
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
