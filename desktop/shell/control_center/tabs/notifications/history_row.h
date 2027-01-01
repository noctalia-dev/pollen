#pragma once

#include "ui/controls/flex.h"
#include "ui/palette.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

class Box;
class Button;
class Glyph;
class IconResolver;
class Image;
class Label;
class Renderer;
struct NotificationDisplayItem;
struct NotificationHistoryEntry;

// The height NotificationHistoryRow::bind() gives a row with the same arguments.
float measureNotificationRow(
    Renderer& renderer, const NotificationDisplayItem& item, const NotificationHistoryEntry& entry, float scale,
    float width, bool expanded, bool showHistoryActions
);

// One recycled card of the history list: a notification, a collapsed group or the header of an expanded group.
class NotificationHistoryRow final : public Flex {
public:
  NotificationHistoryRow(float scale, float fillOpacity);

  void setFillOpacity(float fillOpacity) { m_fillOpacity = fillOpacity; }

  [[nodiscard]] bool isExiting() const noexcept { return m_exitActive; }
  [[nodiscard]] std::uint64_t exitKey() const noexcept { return m_exitKey; }
  void startExit(std::uint64_t key, std::function<void()> onFinished);
  // Cancels a live exit, restores the row, and reports completion.
  void finishExit();
  void resetExit();

  void bind(
      Renderer& renderer, const NotificationDisplayItem& item, const NotificationHistoryEntry& entry, float width,
      bool expanded, bool showHistoryActions, IconResolver& iconResolver, std::optional<ColorSpec> iconTint,
      std::function<void()> onToggleExpanded, std::function<void()> onRemove,
      const std::function<void(uint32_t, const std::string&)>& onAction
  );

private:
  enum class ImageKind {
    None,
    File,
    Raw,
  };

  void showFallbackIcon(Renderer& renderer);
  void bindIcon(Renderer& renderer, const NotificationHistoryEntry& entry, IconResolver& iconResolver, bool group);

  float m_scale = 1.0F;
  float m_fillOpacity = 1.0F;
  Flex* m_card = nullptr;
  Box* m_iconSlot = nullptr;
  Image* m_image = nullptr;
  Glyph* m_fallback = nullptr;
  Label* m_meta = nullptr;
  Button* m_expand = nullptr;
  Button* m_dismiss = nullptr;
  Flex* m_text = nullptr;
  Label* m_summary = nullptr;
  Label* m_site = nullptr;
  Label* m_body = nullptr;
  Flex* m_actionsRow = nullptr;
  Flex* m_badge = nullptr;
  Label* m_badgeLabel = nullptr;
  ImageKind m_imageKind = ImageKind::None;
  std::uint64_t m_rawImageKey = 0;
  Renderer* m_renderer = nullptr;
  std::uint32_t m_exitAnimId = 0;
  std::uint64_t m_exitKey = 0;
  std::function<void()> m_exitFinished;
  bool m_exitActive = false;
};
