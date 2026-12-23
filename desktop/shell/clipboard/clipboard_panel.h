#pragma once

#include "core/timer_manager.h"
#include "shell/panel/panel.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class Button;
class AsyncTextureCache;
class ClipboardService;
class Flex;
class Glyph;
class Image;
class Input;
class InputArea;
class Label;
class Renderer;
class ScrollView;
class ConfigService;
class ClipboardListAdapter;
class VirtualGridView;
struct ClipboardEntry;

class ClipboardPanel : public Panel {
public:
  ClipboardPanel(ClipboardService& clipboard, const ConfigService& config, AsyncTextureCache& asyncTextures);
  ~ClipboardPanel() override;
  void setActivateCallback(std::function<void(const ClipboardEntry&)> callback);

  void create() override;
  void onOpen(std::string_view context) override;
  void onClose() override;

  float preferredWidth() const override;
  float preferredHeight() const override;
  bool fitsContentHeight() const noexcept override { return true; }
  float measureContentHeight(Renderer& renderer, float contentWidth) override;
  LayerShellKeyboard keyboardMode() const override { return LayerShellKeyboard::Exclusive; }
  bool handleGlobalKey(std::uint32_t sym, std::uint32_t modifiers, bool pressed, bool preedit, bool repeat) override;
  InputArea* initialFocusArea() const override;
  PanelPlacement panelPlacement() const noexcept override;

private:
  void doLayout(Renderer& renderer, float width, float height) override;
  void doUpdate(Renderer& renderer) override;
  void onPanelCardOpacityChanged(float opacity) override;
  void schedulePreviewPayloadRefresh(bool debounced);
  // Shows the filtered entries with one selected, or the last one when the list got shorter.
  void showEntries(std::size_t selected, bool debouncePreview = false);
  void updateListState();
  void updatePreviewActions();
  void rebuildPreview(Renderer& renderer);
  void selectIndex(std::size_t index);
  void selectByStorageId(const std::string& storageId);
  void activateSelected(bool paste = true);
  void togglePinSelected();
  void runImageAction();
  void requestClearHistory();
  void clearHistory(bool keepPinned);
  bool handleKeyEvent(std::uint32_t sym, std::uint32_t modifiers);
  void requestDeleteSelectedEntry();
  void deleteSelectedEntry();
  void performDeleteSelectedEntry();
  void resetDeleteConfirmation();
  void resetClearConfirmation();
  void applyFilter();
  void onFilterChanged(const std::string& text);
  std::size_t selectedHistoryIndex() const;
  // Null while nothing is selected.
  const ClipboardEntry* selectedEntry() const;

  ClipboardService& m_clipboard;
  std::function<void(const ClipboardEntry&)> m_activateCallback;
  const ConfigService& m_config;
  AsyncTextureCache& m_asyncTextures;

  Flex* m_rootLayout = nullptr;
  Flex* m_content = nullptr;
  Flex* m_search = nullptr;
  Button* m_clearHistoryButton = nullptr;
  Button* m_clearKeepPinnedButton = nullptr;
  Flex* m_clearConfirmPanel = nullptr;
  Label* m_clearConfirmDesc = nullptr;
  Input* m_filterInput = nullptr;
  VirtualGridView* m_listGrid = nullptr;
  Flex* m_emptyState = nullptr;
  Glyph* m_emptyGlyph = nullptr;
  Label* m_emptyTitle = nullptr;
  Label* m_emptyMessage = nullptr;
  std::unique_ptr<ClipboardListAdapter> m_listAdapter;
  std::vector<std::size_t> m_filteredIndices;
  std::string m_filterQuery;

  Label* m_previewTitle = nullptr;
  Label* m_previewMeta = nullptr;
  Button* m_imageActionButton = nullptr;
  Button* m_pinButton = nullptr;
  Button* m_pasteButton = nullptr;
  Button* m_deleteEntryButton = nullptr;
  Flex* m_deleteConfirmPanel = nullptr;
  ScrollView* m_previewScrollView = nullptr;
  Flex* m_previewContent = nullptr;
  Image* m_previewImage = nullptr;
  Glyph* m_previewPlaceholder = nullptr;

  std::size_t m_selectedIndex = 0;
  std::size_t m_previewPayloadIndex = static_cast<std::size_t>(-1);
  std::size_t m_pendingPreviewPayloadIndex = static_cast<std::size_t>(-1);
  Timer m_previewPayloadDebounceTimer;
  Timer m_filterDebounceTimer;
  std::string m_pendingFilterQuery;
  std::string m_deleteConfirmStorageId;
  std::uint64_t m_lastChangeSerial = 0;
  bool m_clearConfirm = false;
  float m_lastPreviewWidth = -1.0F;
  float m_lastPreviewHeight = -1.0F;
  bool m_pendingScrollToSelected = false;
};
