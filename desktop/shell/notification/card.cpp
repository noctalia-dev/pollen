#include "shell/notification/card.h"

#include "config/config_service.h"
#include "config/config_types.h"
#include "core/log.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "notification/notification_display_name.h"
#include "notification/notification_manager.h"
#include "render/core/texture_manager.h"
#include "render/scene/input_area.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/notification/style.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>
#include <string_view>
#include <utility>

namespace {

  constexpr Logger kLog("notification");

  constexpr float kInnerPad = Style::spaceMd;
  constexpr float kCloseButtonSize = 20.0F;
  constexpr float kCloseGlyphSize = 12.0F;
  constexpr float kIconSize = 45.0F;
  constexpr float kIconSizeCompact = 38.0F;
  constexpr float kIconGlyphSize = 24.0F;
  constexpr float kIconGlyphSizeCompact = 20.0F;
  constexpr float kIconReferenceSize = 36.0F;
  constexpr float kIconTextGap = Style::spaceSm;
  constexpr float kActionGap = Style::spaceXs;
  constexpr float kPreviewMaxHeight = 140.0F;
  constexpr float kProgressInset = Style::spaceMd;
  constexpr float kProgressHeight = 3.0F;
  constexpr float kContentSlideOffset = 12.0F; // subtle foreground slide during reveal/retract
  constexpr int kMaxSummaryLines = 2;
  constexpr int kMaxBodyLines = 3;
  constexpr std::string_view kGlyphIconPrefix = "pollen-glyph:";
  constexpr std::string_view kInlineReplyAction = "inline-reply";

  // Label of `key`, or nullptr without such an action.
  const std::string* findAction(const std::vector<std::string>& actions, std::string_view key) {
    const std::size_t limit = std::min(actions.size(), kMaxNotificationActions * 2);
    for (std::size_t i = 0; i + 1 < limit; i += 2) {
      if (actions[i] == key) {
        return &actions[i + 1];
      }
    }
    return nullptr;
  }

  float iconSize(float scale, bool showActions) { return (showActions ? kIconSize : kIconSizeCompact) * scale; }

  float iconRadius(float size, float scale) {
    const float baseRadius = Style::radiusMd * (size / kIconReferenceSize);
    return std::min(size * 0.5F, Style::scaledRadius(baseRadius, scale));
  }

  float textWidth(const ToastStyle& style, bool showActions) {
    return std::max(
        0.0F,
        style.cardWidth
            - kInnerPad * style.scale * 2.0F
            - iconSize(style.scale, showActions)
            - kIconTextGap * style.scale
    );
  }

  bool showsAppName(const Config& config, const ToastContent& content) {
    return config.notification.showAppName && !StringUtils::isBlank(content.appName);
  }

  ColorSpec borderColor(const NotificationConfig& notification, Urgency urgency) {
    return urgency == Urgency::Critical ? colorSpecFromRole(ColorRole::Error) : notification.borderColor;
  }

  float borderWidth(const NotificationConfig& notification, Urgency urgency, float scale) {
    if (!notification.border) {
      return 0.0F;
    }
    const float width = std::max(0.0F, notification.borderWidth);
    if (urgency == Urgency::Critical) {
      return std::max(Style::emphasizedBorderWidth, width) * scale;
    }
    return width * scale;
  }

  ColorSpec progressColor(Urgency urgency) {
    switch (urgency) {
    case Urgency::Critical:
      return colorSpecFromRole(ColorRole::Error);
    case Urgency::Low:
      return colorSpecFromRole(ColorRole::OnSurface, 0.9F);
    case Urgency::Normal:
    default:
      return colorSpecFromRole(ColorRole::Primary);
    }
  }

  std::unique_ptr<ProgressBar> makeProgressBar(const ToastStyle& style, Urgency urgency) {
    const float height = kProgressHeight * style.scale;
    const float inset = kProgressInset * style.scale;
    return ui::progressBar({
        .fill = progressColor(urgency),
        .track = clearColorSpec(),
        .styleRadius = height * 0.5F,
        .orientation = ProgressBarOrientation::HorizontalCentered,
        .width = std::max(0.0F, style.cardWidth - inset * 2.0F),
        .height = height,
        .configure = [inset](ProgressBar& progress) { progress.setPosition(inset, 0.0F); },
    });
  }

  std::unique_ptr<Flex> makeContentRow(const ToastStyle& style) {
    return ui::row({
        .align = FlexAlign::Start,
        .gap = kIconTextGap * style.scale,
        .padding = kInnerPad * style.scale,
        .width = style.cardWidth,
    });
  }

  // Column with the summary and body, which every toast starts with.
  std::unique_ptr<Flex> makeTextColumn(const ToastContent& content, float width, float scale) {
    auto column = ui::column(
        {
            .align = FlexAlign::Stretch,
            .width = width,
        },
        ui::label({
            .text = StringUtils::trimLeadingBlankLines(content.summary),
            .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::Bold},
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .maxWidth = std::max(0.0F, width - kCloseButtonSize * scale - Style::spaceSm * scale),
            .maxLines = kMaxSummaryLines,
        })
    );
    if (!StringUtils::isBlank(content.body)) {
      column->addChild(
          ui::label({
              .text = StringUtils::trimLeadingBlankLines(content.body),
              .font = {.size = Style::fontSizeBody * scale},
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .maxWidth = width,
              .maxLines = kMaxBodyLines,
          })
      );
    }
    return column;
  }

  // Preview size inside the text column: full width at the image's aspect, capped in height.
  std::pair<float, float> previewSize(const NotificationPreview& preview, float maxWidth, float scale) {
    if (preview.width <= 0 || preview.height <= 0 || maxWidth <= 0.0F) {
      return {0.0F, 0.0F};
    }
    const float aspect = static_cast<float>(preview.width) / static_cast<float>(preview.height);
    float height = maxWidth / aspect;
    float width = maxWidth;
    const float maxHeight = kPreviewMaxHeight * scale;
    if (height > maxHeight) {
      height = maxHeight;
      width = height * aspect;
    }
    return {std::round(width), std::round(height)};
  }

  std::unique_ptr<Flex>
  makePreviewRow(Renderer& renderer, const NotificationPreview& preview, float maxWidth, float scale, bool load) {
    const auto [width, height] = previewSize(preview, maxWidth, scale);
    auto row = ui::row({
        .align = FlexAlign::Start,
        .paddingV = Style::spaceXs * scale,
        .width = maxWidth,
    });
    auto image = ui::image({
        .fit = ImageFit::Cover,
        .radius = Style::scaledRadius(Style::radiusMd, scale),
        .width = width,
        .height = height,
    });
    if (load) {
      image->setSourceFile(
          renderer, preview.path, {.targetSize = static_cast<int>(std::ceil(std::max(width, height)))}
      );
    }
    row->addChild(std::move(image));
    return row;
  }

  std::unique_ptr<Button>
  makeActionButton(const std::string& actionKey, const std::string& label, bool icon, float scale) {
    if (icon) {
      auto button = ui::button({
          .glyph = actionKey,
          .glyphSize = Style::fontSizeBody * scale,
          .variant = ButtonVariant::Default,
          .padding = Style::spaceXs * scale,
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = scale,
      });
      button->setTooltip(label);
      return button;
    }
    return ui::button({
        .text = label,
        .font = TextFont{.size = Style::fontSizeCaption * scale},
        .variant = ButtonVariant::Default,
    });
  }

  // Wrapped rows with one button per action; nullptr when there is nothing to show. `wire` connects each
  // button to its action.
  std::unique_ptr<Flex> makeActionsRow(
      Renderer& renderer, const ToastContent& content, const ToastStyle& style,
      const std::function<void(Button&, const std::string& actionKey)>& wire
  ) {
    std::vector<std::unique_ptr<Button>> buttons;
    const auto& actions = content.actions;
    const std::size_t limit = std::min(actions.size(), kMaxNotificationActions * 2);
    for (std::size_t i = 0; i + 1 < limit; i += 2) {
      const std::string& actionKey = actions[i];
      if (actionKey.empty() || actionKey == "default") {
        continue;
      }
      const std::string label =
          StringUtils::isBlank(actions[i + 1]) ? i18n::tr("notifications.actions.fallback") : actions[i + 1];
      auto button = makeActionButton(actionKey, label, content.actionIcons, style.scale);
      if (wire) {
        wire(*button, actionKey);
      }
      buttons.push_back(std::move(button));
    }
    if (buttons.empty()) {
      return nullptr;
    }

    const float gap = kActionGap * style.scale;
    const float maxWidth = textWidth(style, true);
    auto row = ui::column({
        .align = FlexAlign::Stretch,
        .justify = FlexJustify::Start,
        .gap = gap,
        .padding = Style::spaceXs * style.scale,
    });
    populateRowContainer(*row, wrapButtonsIntoRows(renderer, buttons, maxWidth, gap), maxWidth, gap);
    row->setSize(maxWidth, 0.0F);
    row->layout(renderer);
    return row;
  }

  std::unique_ptr<Flex> makeAppNameRow(const std::string& appName, float width, float scale) {
    return ui::row(
        {
            .align = FlexAlign::Center,
            .justify = FlexJustify::End,
            .padding = Style::spaceXs * scale,
            .width = width,
        },
        ui::label({
            .text = appName,
            .font = {.size = Style::fontSizeMini * scale},
            .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
            .maxWidth = width,
            .maxLines = 1,
            .textAlign = TextAlign::End,
        })
    );
  }

  std::unique_ptr<Glyph>
  makeIconGlyph(Renderer& renderer, std::string_view name, float slotSize, float glyphSize, bool visible) {
    return ui::glyph({
        .glyph = std::string(name),
        .glyphSize = glyphSize,
        .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
        .visible = visible,
        .configure = [slotSize, &renderer](Glyph& glyph) {
          glyph.measure(renderer);
          glyph.setPosition(
              std::round((slotSize - glyph.width()) * 0.5F), std::round((slotSize - glyph.height()) * 0.5F)
          );
        },
    });
  }

  std::unique_ptr<Image> makeIconImage(float size, float scale) {
    return ui::image({
        .fit = ImageFit::Cover,
        .radius = iconRadius(size, scale),
        .width = size,
        .height = size,
        .configure = [](Image& image) { image.setPosition(0.0F, 0.0F); },
    });
  }

  // The image-data avatar of the notification; nullptr when it cannot be drawn.
  std::unique_ptr<Image> makeAvatar(Renderer& renderer, const ToastContent& content, float size, float scale) {
    const auto& image = *content.imageData;
    if (image.width <= 0 || image.height <= 0 || image.data.empty()) {
      kLog.warn(
          "notification toast: invalid image-data avatar for #{} ({}x{}, bytes={})", content.notificationId,
          image.width, image.height, image.data.size()
      );
      return nullptr;
    }
    const bool validMetadata = image.bitsPerSample == 8
        && ((image.channels == 4 && image.hasAlpha) || (image.channels == 3 && !image.hasAlpha));
    if (!validMetadata) {
      kLog.warn(
          "notification toast: unsupported image-data avatar metadata for #{} (alpha={}, bits={}, channels={})",
          content.notificationId, image.hasAlpha, image.bitsPerSample, image.channels
      );
      return nullptr;
    }
    auto avatar = makeIconImage(size, scale);
    const PixmapFormat format = image.channels == 3 ? PixmapFormat::RGB : PixmapFormat::RGBA;
    if (!avatar->setSourceRaw(
            renderer, image.data.data(), image.data.size(), image.width, image.height, image.rowStride, format, true
        )) {
      kLog.warn(
          "notification toast: failed to load image-data avatar for #{} ({}x{}, bytes={})", content.notificationId,
          image.width, image.height, image.data.size()
      );
      return nullptr;
    }
    return avatar;
  }

  float contentOpacityForReveal(float reveal) { return std::clamp((reveal - 0.15F) / 0.85F, 0.0F, 1.0F); }

} // namespace

ToastContent::ToastContent(const Notification& notification)
    : notificationId(notification.id), appName(notificationDisplayAppName(notification)), summary(notification.summary),
      body(notification.body), actions(notification.actions), icon(notification.icon),
      iconIsAppIcon(notification.iconIsAppIcon), imageData(notification.imageData),
      actionIcons(notification.actionIcons), preview(notification.preview), urgency(notification.urgency),
      displayDurationMs(notification.timeout > 0 ? notification.timeout : -1) {}

bool ToastContent::hasAction(std::string_view key) const { return findAction(actions, key) != nullptr; }

void ToastCard::applyReveal(const ToastStyle& style, float reveal, float y) const {
  const float amount = std::clamp(reveal, 0.0F, 1.0F);
  const float slide = std::round(kContentSlideOffset * style.scale * (1.0F - amount));
  const float edge = style.sidePadding;
  foreground->setOpacity(contentOpacityForReveal(amount));

  switch (style.reveal) {
  case ToastStyle::Reveal::FromLeft:
    root->setPosition(edge, y);
    root->setFrameSize(std::round(style.cardWidth * amount), height);
    content->setPosition(0.0F, 0.0F);
    foreground->setPosition(-slide, 0.0F);
    break;
  case ToastStyle::Reveal::FromRight: {
    const float visibleWidth = std::round(style.cardWidth * amount);
    const float hiddenWidth = style.cardWidth - visibleWidth;
    root->setPosition(edge + hiddenWidth, y);
    root->setFrameSize(visibleWidth, height);
    content->setPosition(-hiddenWidth, 0.0F);
    foreground->setPosition(slide, 0.0F);
    break;
  }
  case ToastStyle::Reveal::FromTop:
    root->setPosition(edge, y);
    root->setFrameSize(style.cardWidth, std::round(height * amount));
    content->setPosition(0.0F, 0.0F);
    foreground->setPosition(0.0F, -slide);
    break;
  case ToastStyle::Reveal::FromBottom: {
    const float visibleHeight = std::round(height * amount);
    const float hiddenHeight = height - visibleHeight;
    root->setPosition(edge, y + hiddenHeight);
    root->setFrameSize(style.cardWidth, visibleHeight);
    content->setPosition(0.0F, -hiddenHeight);
    foreground->setPosition(0.0F, slide);
    break;
  }
  }
}

float ToastCard::revealed(const ToastStyle& style) const {
  switch (style.reveal) {
  case ToastStyle::Reveal::FromLeft:
  case ToastStyle::Reveal::FromRight:
    return std::clamp(root->width() / style.cardWidth, 0.0F, 1.0F);
  case ToastStyle::Reveal::FromTop:
  case ToastStyle::Reveal::FromBottom:
    return height > 0.0F ? std::clamp(root->height() / height, 0.0F, 1.0F) : 0.0F;
  }
  return 0.0F;
}

ToastCardBuilder::ToastCardBuilder(ConfigService& config, ToastIcons& icons, ToastCardCallbacks callbacks)
    : m_config(config), m_icons(icons), m_callbacks(std::move(callbacks)) {}

bool ToastCardBuilder::showsProgress(const ToastContent& content) const {
  return m_config.config().notification.showProgressBar
      && (content.displayDurationMs >= 0 || content.urgency == Urgency::Critical);
}

float ToastCardBuilder::measure(Renderer& renderer, const ToastContent& content) const {
  const Config& config = m_config.config();
  const ToastStyle style(config);
  const bool showActions = config.notification.showActions;
  const float size = iconSize(style.scale, showActions);
  const float width = textWidth(style, showActions);

  auto card = ui::column({.maxHeight = style.maxCardHeight(), .clipChildren = true, .width = style.cardWidth});
  if (showsProgress(content)) {
    card->addChild(makeProgressBar(style, content.urgency));
  }
  auto textColumn = makeTextColumn(content, width, style.scale);
  if (content.preview.has_value()) {
    textColumn->addChild(makePreviewRow(renderer, *content.preview, width, style.scale, false));
  }
  if (showActions) {
    if (auto actionsRow = makeActionsRow(renderer, content, style, {}); actionsRow != nullptr) {
      textColumn->addChild(std::move(actionsRow));
    }
  }
  if (showsAppName(config, content)) {
    textColumn->addChild(makeAppNameRow(content.appName, width, style.scale));
  }

  auto contentRow = makeContentRow(style);
  contentRow->addChild(ui::node({.width = size, .height = size}));
  contentRow->addChild(std::move(textColumn));
  card->addChild(std::move(contentRow));
  card->layout(renderer);
  return std::ceil(std::min(style.maxCardHeight(), card->height()));
}

std::unique_ptr<InputArea> ToastCardBuilder::build(
    ToastCard& card, Renderer& renderer, const ToastContent& content, wl_surface* source, std::function<void()> redraw
) {
  const Config& config = m_config.config();
  const ToastStyle style(config);
  const float scale = style.scale;
  const float maxCardHeight = style.maxCardHeight();
  const bool showActions = config.notification.showActions;
  const float width = textWidth(style, showActions);
  const std::uint32_t id = content.notificationId;
  // The builder outlives its cards, so their handlers may refer to its callbacks.
  const ToastCardCallbacks& callbacks = m_callbacks;

  card = {};
  auto viewport = ui::inputArea({});
  card.root = viewport.get();
  viewport->setAcceptedButtons(InputArea::buttonMask({BTN_LEFT, BTN_RIGHT}));
  viewport->setOnClick([&callbacks, id, source,
                        hasDefaultAction = content.hasAction("default")](const InputArea::PointerData& data) {
    if (data.button == BTN_RIGHT) {
      callbacks.dismiss(id);
    } else if (data.button == BTN_LEFT && hasDefaultAction) {
      callbacks.invokeAction(id, "default", source);
    }
  });
  viewport->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
  viewport->setOnEnter([&callbacks, id, root = card.root,
                        hasDefaultAction = content.hasAction("default")](const InputArea::PointerData&) {
    root->setCursorShape(
        hasDefaultAction ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT
    );
    callbacks.hoverChanged(id, true);
  });
  viewport->setOnLeave([&callbacks, id, root = card.root] {
    root->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    callbacks.hoverChanged(id, false);
  });

  auto cardRoot = ui::node({.out = &card.content});

  auto foreground = ui::column({
      .maxHeight = maxCardHeight,
      .clipChildren = true,
      .width = style.cardWidth,
  });
  card.foreground = foreground.get();

  if (showsProgress(content)) {
    auto progressBar = makeProgressBar(style, content.urgency);
    card.progressBar = progressBar.get();
    foreground->addChild(std::move(progressBar));
  }

  auto contentRow = makeContentRow(style);
  contentRow->addChild(buildIcon(renderer, content, scale, std::move(redraw)));

  auto textColumn = makeTextColumn(content, width, scale);
  if (content.preview.has_value()) {
    textColumn->addChild(makePreviewRow(renderer, *content.preview, width, scale, true));
  }
  if (showActions) {
    auto actionsRow = makeActionsRow(renderer, content, style, [&](Button& button, const std::string& actionKey) {
      button.setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
      button.setOnEnter([&callbacks, id] { callbacks.hoverChanged(id, true); });
      button.setOnLeave([&callbacks, id] { callbacks.hoverChanged(id, false); });
      button.setOnClick([&callbacks, id, actionKey, source] { callbacks.invokeAction(id, actionKey, source); });
    });
    if (actionsRow != nullptr) {
      card.actionsRow = actionsRow.get();
      textColumn->addChild(std::move(actionsRow));
    }
    if (content.hasAction(kInlineReplyAction)) {
      textColumn->addChild(buildReplyRow(card, content, width, scale, source));
    }
  }
  if (showsAppName(config, content)) {
    textColumn->addChild(makeAppNameRow(content.appName, width, scale));
  }

  contentRow->addChild(std::move(textColumn));
  foreground->addChild(std::move(contentRow));
  foreground->layout(renderer);

  card.height = std::min(maxCardHeight, foreground->height());
  cardRoot->setSize(style.cardWidth, card.height);
  viewport->setSize(style.cardWidth, card.height);
  viewport->setClipChildren(true);

  cardRoot->addChild(
      ui::box({
          .width = style.cardWidth,
          .height = card.height,
          .configure = [scale, &notification = config.notification, urgency = content.urgency](Box& box) {
            box.setCardStyle(scale);
            box.setFill(colorSpecFromRole(ColorRole::Surface, notification.backgroundOpacity));
            box.setBorder(borderColor(notification, urgency), borderWidth(notification, urgency, scale));
          },
      })
  );
  cardRoot->addChild(std::move(foreground));

  const float closeSize = kCloseButtonSize * scale;
  cardRoot->addChild(
      ui::button({
          .glyph = "close",
          .glyphSize = kCloseGlyphSize * scale,
          .variant = ButtonVariant::Ghost,
          .minWidth = closeSize,
          .minHeight = closeSize,
          .padding = 0.0F,
          .onClick = [&callbacks, id] { callbacks.dismiss(id); },
          .onEnter = [&callbacks, id] { callbacks.hoverChanged(id, true); },
          .onLeave = [&callbacks, id] { callbacks.hoverChanged(id, false); },
          .configure =
              [&style, closeSize](Button& button) {
                const float pad = kInnerPad * style.scale;
                button.setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER);
                button.setPosition(style.cardWidth - pad - closeSize, pad);
              },
      })
  );
  cardRoot->layout(renderer);
  viewport->addChild(std::move(cardRoot));

  return viewport;
}

std::unique_ptr<Node> ToastCardBuilder::buildIcon(
    Renderer& renderer, const ToastContent& content, float scale, std::function<void()> redraw
) {
  const Config& config = m_config.config();
  const bool showActions = config.notification.showActions;
  const float size = iconSize(scale, showActions);
  const float glyphSize = (showActions ? kIconGlyphSize : kIconGlyphSizeCompact) * scale;
  auto slot = ui::node({.width = size, .height = size});

  const bool isGlyph = content.icon.has_value()
      && content.icon->starts_with(kGlyphIconPrefix)
      && content.icon->size() > kGlyphIconPrefix.size();
  Image* fileIcon = nullptr;
  bool assigned = false;
  if (isGlyph) {
    const auto name = std::string_view(*content.icon).substr(kGlyphIconPrefix.size());
    slot->addChild(makeIconGlyph(renderer, name, size, glyphSize, true));
    assigned = true;
  } else if (content.imageData.has_value()) {
    if (auto avatar = makeAvatar(renderer, content, size, scale); avatar != nullptr) {
      slot->addChild(std::move(avatar));
      assigned = true;
    }
  }

  if (!assigned && content.icon.has_value() && !content.icon->empty()) {
    const std::string path = m_icons.resolve(*content.icon, static_cast<int>(std::round(size)));
    if (!path.empty()) {
      auto appIcon = makeIconImage(size, scale);
      appIcon->setAppIconColorization(effectiveShellAppIconColorizationTint(
          config.shell, content.iconIsAppIcon && config.notification.colorizeIcons
      ));
      appIcon->setSourceFile(renderer, path, {.targetSize = static_cast<int>(std::round(size))});
      if (appIcon->loadState() != ImageLoadState::Failed) {
        fileIcon = static_cast<Image*>(slot->addChild(std::move(appIcon)));
        assigned = true;
      } else {
        kLog.warn("notification toast: failed to load icon image for #{} from '{}'", content.notificationId, path);
      }
    }
  }

  // The bell stays hidden behind a loading file icon and only appears if its decode fails.
  auto* fallbackGlyph = slot->addChild(makeIconGlyph(renderer, "bell", size, glyphSize, !assigned));
  if (fileIcon != nullptr) {
    fileIcon->setAsyncReadyCallback([fileIcon, fallbackGlyph, id = content.notificationId, redraw = std::move(redraw)] {
      if (fileIcon->loadState() == ImageLoadState::Failed) {
        kLog.warn("notification toast: failed to load icon image for #{} from '{}'", id, fileIcon->sourcePath());
        fileIcon->setVisible(false);
        fallbackGlyph->setVisible(true);
      }
      redraw();
    });
  }
  return slot;
}

// Hidden until the user picks the reply action.
std::unique_ptr<Node> ToastCardBuilder::buildReplyRow(
    ToastCard& card, const ToastContent& content, float width, float scale, wl_surface* source
) {
  const std::uint32_t id = content.notificationId;
  const ToastCardCallbacks& callbacks = m_callbacks;

  auto row = ui::row({
      .align = FlexAlign::Center,
      .gap = Style::spaceSm * scale,
      .padding = Style::spaceXs * scale,
      .width = width,
      .visible = false,
      .participatesInLayout = false,
  });
  card.replyRow = row.get();

  row->addChild(
      ui::input({
          .out = &card.replyInput,
          .placeholder = *findAction(content.actions, kInlineReplyAction),
          .font = TextFont{.size = Style::fontSizeCaption * scale},
          .controlHeight = Style::controlHeightSm * scale,
          .horizontalPadding = Style::spaceSm * scale,
          .frameVisible = true,
          .flexGrow = 1.0F,
          .onSubmit = [&callbacks, id, source](const std::string& text) { callbacks.submitReply(id, text, source); },
          .configure =
              [&callbacks, id](Input& input) {
                InputArea* const area = input.inputArea();
                area->setOnFocusGain([&callbacks, id] { callbacks.replyFocusChanged(id, true); });
                area->setOnFocusLoss([&callbacks, id] { callbacks.replyFocusChanged(id, false); });
                // Pointer hover must not restyle the field; only real focus should show the active chrome.
                area->setOnEnter([&callbacks, id](const InputArea::PointerData&) { callbacks.hoverChanged(id, true); });
                area->setOnLeave([&callbacks, id] { callbacks.hoverChanged(id, false); });
              },
      })
  );
  row->addChild(
      ui::button({
          .glyph = "send",
          .glyphSize = Style::fontSizeBody * scale,
          .variant = ButtonVariant::Default,
          .minWidth = Style::controlHeightSm * scale,
          .minHeight = Style::controlHeightSm * scale,
          .padding = Style::spaceXs * scale,
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = scale,
          .onClick = [&callbacks, id, source] { callbacks.submitReply(id, {}, source); },
          .onEnter = [&callbacks, id] { callbacks.hoverChanged(id, true); },
          .onLeave = [&callbacks, id] { callbacks.hoverChanged(id, false); },
          .configure = [](Button& button) { button.setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER); },
      })
  );
  return row;
}
