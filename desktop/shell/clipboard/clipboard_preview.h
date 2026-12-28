#pragma once

#include "core/timer_manager.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>

class Button;
class ClipboardHistory;
class ConfigService;
class Flex;
class Glyph;
class Image;
class Label;
class Renderer;
class ScrollView;
struct Color;
struct ClipboardEntry;

// Shows the payload of one history entry as text, a color or an image, above the actions for that entry.
class ClipboardPreview {
public:
  struct Callbacks {
    std::function<void()> togglePin;
    std::function<void()> requestDelete;
    std::function<void()> copy;
    std::function<void()> paste;
  };

  ClipboardPreview(ClipboardHistory& history, const ConfigService& config, Callbacks callbacks);

  std::unique_ptr<Flex> create(float scale);
  // The scene is about to be destroyed.
  void onClose();

  // Switches to a history entry, or to none. Debouncing puts off loading its payload while the selection moves.
  void show(std::optional<std::size_t> historyIndex, bool debounced = false);
  void updateActions(bool deleteArmed);

  // True when the content no longer matches the entry or the space the last layout gave it.
  [[nodiscard]] bool needsRebuild() const;
  void rebuild(Renderer& renderer);

private:
  // Null while nothing is selected.
  const ClipboardEntry* entry() const;
  void addImage(Renderer& renderer, const ClipboardEntry& entry, float width, float height);
  void addColor(const Color& color, float width, float height);
  void addText(float width);
  bool showLoadedImage();
  // Opens the image with the configured command, or in the default app without one.
  void openImage();

  ClipboardHistory& m_history;
  const ConfigService& m_config;
  Callbacks m_callbacks;
  float m_scale = 1.0F;

  Label* m_title = nullptr;
  Label* m_meta = nullptr;
  ScrollView* m_scroll = nullptr;
  Image* m_image = nullptr;
  Glyph* m_placeholder = nullptr;
  Button* m_pinButton = nullptr;
  Button* m_openImageButton = nullptr;
  Button* m_deleteButton = nullptr;
  Button* m_pasteButton = nullptr;

  std::optional<std::size_t> m_historyIndex;
  // The entry whose payload may be loaded.
  std::optional<std::size_t> m_payloadIndex;
  Timer m_payloadTimer;
  // Viewport size the content was built for. Negative after the entry changed.
  float m_builtWidth = -1.0F;
  float m_builtHeight = -1.0F;
};
