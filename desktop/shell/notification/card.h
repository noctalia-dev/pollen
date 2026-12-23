#pragma once

#include "notification/notification.h"
#include "shell/notification/icons.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ConfigService;
class Input;
class InputArea;
class Node;
class ProgressBar;
class Renderer;
struct ToastStyle;
struct wl_surface;

// What a toast shows.
struct ToastContent {
  explicit ToastContent(const Notification& notification);

  bool hasAction(std::string_view key) const;

  std::uint32_t notificationId = 0;
  std::string appName;
  std::string summary;
  std::string body;
  std::vector<std::string> actions;
  std::optional<std::string> icon;
  bool iconIsAppIcon = false;
  std::optional<NotificationImageData> imageData;
  bool actionIcons = false;
  std::optional<NotificationPreview> preview;
  Urgency urgency = Urgency::Normal;
  int displayDurationMs = 0; // -1 = persistent (no auto-dismiss)
};

// The live parts of a built card. The scene owns the nodes; they all sit below `root`.
struct ToastCard {
  // Clips the card to its revealed part, which may be anywhere between nothing and the full card.
  InputArea* root = nullptr;
  Node* content = nullptr;
  Node* foreground = nullptr;
  ProgressBar* progressBar = nullptr;
  Node* actionsRow = nullptr;
  Node* replyRow = nullptr;
  Input* replyInput = nullptr;
  // Laid out at the render scale of the card's surface, so it can differ between outputs.
  float height = 0.0F;

  void applyReveal(const ToastStyle& style, float reveal, float y) const;
  float revealed(const ToastStyle& style) const;
};

// What the user does with a card. `durationMs` is the display duration the card was built with.
struct ToastCardCallbacks {
  std::function<void(std::uint32_t id, int durationMs, bool hovered)> hoverChanged;
  std::function<void(std::uint32_t id, int durationMs, bool focused)> replyFocusChanged;
  std::function<void(std::uint32_t id)> dismiss;
  std::function<void(std::uint32_t id, const std::string& action, wl_surface* source)> invokeAction;
  // `text` is empty when the send button was pressed.
  std::function<void(std::uint32_t id, const std::string& text, wl_surface* source)> submitReply;
};

// Builds toast cards. Must outlive them.
class ToastCardBuilder {
public:
  ToastCardBuilder(ConfigService& config, ToastIcons& icons, ToastCardCallbacks callbacks);

  const ToastCardCallbacks& callbacks() const noexcept { return m_callbacks; }

  // `source` is the surface that hosts the card; `redraw` runs when an icon finishes loading. The card
  // root reports clicks but not hover.
  std::unique_ptr<InputArea> build(
      ToastCard& card, Renderer& renderer, const ToastContent& content, wl_surface* source, std::function<void()> redraw
  );
  // Height the card will have, before a surface exists to build it on.
  float measure(Renderer& renderer, const ToastContent& content) const;
  bool showsProgress(const ToastContent& content) const;

private:
  std::unique_ptr<Node>
  buildIcon(Renderer& renderer, const ToastContent& content, float scale, std::function<void()> redraw);
  std::unique_ptr<Node>
  buildReplyRow(ToastCard& card, const ToastContent& content, float width, float scale, wl_surface* source);

  ConfigService& m_config;
  ToastIcons& m_icons;
  ToastCardCallbacks m_callbacks;
};
