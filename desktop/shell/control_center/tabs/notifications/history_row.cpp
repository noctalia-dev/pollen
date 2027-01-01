#include "shell/control_center/tabs/notifications/history_row.h"

#include "app/xdg_paths.h"
#include "i18n/i18n.h"
#include "icons/icon_resolver.h"
#include "notification/notification_display_name.h"
#include "notification/notification_manager.h"
#include "render/animation/animation_manager.h"
#include "render/core/renderer.h"
#include "render/core/texture_manager.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/notifications/history_model.h"
#include "shell/panel/panel_manager.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/controls/glyph.h"
#include "ui/controls/image.h"
#include "ui/controls/label.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace control_center;

namespace {

  constexpr float kHistoryIconSize = Style::controlHeightSm + Style::spaceXs;
  constexpr float kGroupChildIndent = Style::spaceLg;
  constexpr float kGroupBadgePaddingV = Style::spaceXs * 0.25F;
  constexpr float kNotificationActionButtonSize = Style::controlHeightSm;
  constexpr int kSummaryMaxLines = 2;
  constexpr int kBodyMaxLines = 3;
  constexpr int kExpandedMaxLines = 500;

  float notificationIconRadius(float iconSize, float localScale) {
    const float baseRadius = Style::radiusMd * (iconSize / kHistoryIconSize);
    return std::min(iconSize * 0.5F, Style::scaledRadius(baseRadius, localScale));
  }

  std::string historyActionLabel(std::string_view actionKey, std::string_view actionLabel) {
    if (!StringUtils::isBlank(actionLabel)) {
      return std::string(actionLabel);
    }
    if (actionKey == "default") {
      return i18n::tr("notifications.actions.open");
    }
    if (actionKey == "inline-reply") {
      return i18n::tr("notifications.inline-reply.button");
    }
    return i18n::tr("notifications.actions.fallback");
  }

  void populateHistoryActions(
      Renderer& renderer, Flex& container, const Notification& notification, float width, float scale,
      const std::function<void(uint32_t, const std::string&)>& onAction
  ) {
    const auto& actions = notification.actions;
    std::vector<std::unique_ptr<Button>> buttons;
    const std::size_t limit = std::min(actions.size(), kMaxNotificationActions * 2);
    for (std::size_t i = 0; i + 1 < limit; i += 2) {
      const std::string& actionKey = actions[i];
      if (actionKey.empty() || (notification.actionIcons && actionKey == "default")) {
        continue;
      }
      buttons.push_back(
          ui::button({
              .text = historyActionLabel(actionKey, actions[i + 1]),
              .font = TextFont{.size = Style::fontSizeCaption * scale},
              .variant = ButtonVariant::Default,
              .onClick = [onAction, id = notification.id, key = actionKey] { onAction(id, key); },
          })
      );
    }

    auto rows = wrapButtonsIntoRows(renderer, buttons, width, Style::spaceXs * scale);
    populateRowContainer(container, std::move(rows), width, Style::spaceXs * scale);
  }

  float measureHistoryActionsRowHeight(
      Renderer& renderer, const Notification& notification, float cardTextWidth, float scale
  ) {
    if (notification.actions.empty()) {
      return 0.0F;
    }
    auto container = ui::column({
        .align = FlexAlign::Stretch,
        .gap = Style::spaceXs * scale,
    });
    populateHistoryActions(renderer, *container, notification, cardTextWidth, scale, {});

    if (container->children().empty()) {
      return 0.0F;
    }

    container->setSize(cardTextWidth, 0.0F);
    container->layout(renderer);
    return container->height();
  }

  std::string relativeMetaLine(const Notification& n) {
    if (n.receivedWallClock.has_value()) {
      return formatTimeAgo(*n.receivedWallClock);
    }
    return formatElapsedSince(n.receivedTime);
  }

  float
  measuredTextHeight(Renderer& renderer, std::string_view text, const TextFont& font, float maxWidth, int maxLines) {
    if (text.empty()) {
      return 0.0F;
    }
    const auto bounds = renderer.measureText(text, font, maxWidth, maxLines);
    return std::max(0.0F, bounds.bottom - bounds.top);
  }

  bool canExpandText(
      Renderer& renderer, std::string_view text, const TextFont& font, float maxWidth, int collapsedMaxLines
  ) {
    if (text.empty()) {
      return false;
    }

    const float collapsedHeight = measuredTextHeight(renderer, text, font, maxWidth, collapsedMaxLines);
    const float expandedHeight = measuredTextHeight(renderer, text, font, maxWidth, kExpandedMaxLines);
    return expandedHeight > collapsedHeight + 0.5F;
  }

  struct NotificationCardMetrics {
    NotificationDisplayText text;
    float textGap = 0.0F;
    std::string metaLine;
    bool canExpand = false;
    bool expanded = false;
    float height = 0.0F;
    float cardTextWidth = 0.0F;
    float metaTextWidth = 0.0F;
  };

  NotificationCardMetrics measureNotificationCard(
      Renderer& renderer, const NotificationDisplayItem& item, const NotificationHistoryEntry& entry, float scale,
      float width, bool expandedRequested, bool showHistoryActions
  ) {
    NotificationCardMetrics metrics;
    const bool isHeader = item.kind == NotificationDisplayItemKind::GroupHeader;
    const bool isGroup = item.kind == NotificationDisplayItemKind::CollapsedGroup || isHeader;
    const float cardWidth = std::max(0.0F, width);
    const float cardHorizontalPadding = Style::spaceMd * scale * 2.0F;
    const float childIndent =
        (item.kind == NotificationDisplayItemKind::GroupChild) ? (kGroupChildIndent * scale) : 0.0F;
    metrics.cardTextWidth = std::max(0.0F, cardWidth - cardHorizontalPadding - childIndent);

    if (!isHeader) {
      auto& text = metrics.text;
      text = notificationDisplayText(entry.notification);
      if (text.summary.empty()) {
        text.summary = i18n::tr("control-center.notifications.untitled");
      }
      metrics.textGap = (text.site.empty() ? Style::spaceSm : kCompactTextGap) * scale;

      const bool summaryExpandable = canExpandText(
          renderer, text.summary, {.size = Style::fontSizeBody * scale, .weight = FontWeight::Bold},
          metrics.cardTextWidth, kSummaryMaxLines
      );
      bool bodyLineTruncated = false;
      auto collapsedBody = StringUtils::truncateByLines(text.body, kBodyMaxLines, &bodyLineTruncated);
      const bool bodyExpandable = bodyLineTruncated
          || canExpandText(renderer, text.body, {.size = Style::fontSizeBody * scale}, metrics.cardTextWidth,
                           kBodyMaxLines);
      metrics.canExpand = isGroup || summaryExpandable || bodyExpandable;
      metrics.expanded = !isGroup && metrics.canExpand && expandedRequested;
      if (!metrics.expanded) {
        text.body = std::move(collapsedBody);
      }
    } else {
      metrics.canExpand = true;
      metrics.expanded = true;
    }

    const float iconPx = kHistoryIconSize * scale;
    const float iconColumn = iconPx + Style::spaceSm * scale;
    const float actionButtonSize = kNotificationActionButtonSize * scale;
    const float actionButtonsGap = Style::spaceXs * scale;
    const float headerActionsWidth =
        actionButtonSize + (metrics.canExpand ? (actionButtonsGap + actionButtonSize) : 0.0F);

    float badgeWidth = 0.0F;
    if (isGroup) {
      const std::string badgeText = std::to_string(item.totalCount);
      const float labelW =
          renderer.measureText(badgeText, {.size = kBadgeFontSize * scale, .weight = FontWeight::Bold}).width;
      const float paddingH = Style::spaceXs * scale * 2.0F;
      badgeWidth = paddingH + labelW + (Style::spaceSm * scale);
    }

    const float leftClusterWidth = metrics.cardTextWidth - headerActionsWidth;
    metrics.metaTextWidth = std::max(0.0F, leftClusterWidth - iconColumn - badgeWidth);

    if (isHeader) {
      metrics.metaLine = item.appName;
    } else if (item.kind == NotificationDisplayItemKind::CollapsedGroup) {
      metrics.metaLine = item.appName + " • " + relativeMetaLine(entry.notification);
    } else {
      metrics.metaLine = notificationDisplayAppName(entry.notification) + " • " + relativeMetaLine(entry.notification);
    }

    const float metaHeight =
        measuredTextHeight(renderer, metrics.metaLine, {.size = Style::fontSizeMini * scale}, metrics.metaTextWidth, 0);
    const float badgeHeight = isGroup ? ((kBadgeFontSize + (kGroupBadgePaddingV * 2.0F)) * scale) : 0.0F;
    const float headerHeight = std::max({iconPx, actionButtonSize, metaHeight, badgeHeight});
    const float paddingY = (Style::spaceSm + Style::spaceXs) * scale * 2.0F;

    if (isHeader) {
      metrics.height = paddingY + headerHeight;
      return metrics;
    }

    const auto& text = metrics.text;
    float textHeight = measuredTextHeight(
        renderer, text.summary, {.size = Style::fontSizeBody * scale, .weight = FontWeight::Bold},
        metrics.cardTextWidth, metrics.expanded ? kExpandedMaxLines : kSummaryMaxLines
    );
    if (!text.site.empty()) {
      textHeight += metrics.textGap;
      textHeight +=
          measuredTextHeight(renderer, text.site, {.size = Style::fontSizeCaption * scale}, metrics.cardTextWidth, 1);
    }
    if (!text.body.empty()) {
      textHeight += metrics.textGap;
      textHeight += measuredTextHeight(
          renderer, text.body, {.size = Style::fontSizeBody * scale}, metrics.cardTextWidth,
          metrics.expanded ? kExpandedMaxLines : kBodyMaxLines
      );
    }

    const float actionsRowHeight = showHistoryActions
        ? measureHistoryActionsRowHeight(renderer, entry.notification, metrics.cardTextWidth, scale)
        : 0.0F;

    const float gaps = Style::spaceSm * scale * (actionsRowHeight > 0.5F ? 2.0F : 1.0F);
    metrics.height = paddingY + headerHeight + textHeight + actionsRowHeight + gaps;
    return metrics;
  }

  std::uint64_t rawImageKey(const NotificationHistoryEntry& entry) {
    return (static_cast<std::uint64_t>(entry.notification.id) << 32U) ^ entry.eventSerial;
  }

  std::unique_ptr<Button> makeActionButton(std::string_view glyph, float scale) {
    return ui::button({
        .glyph = std::string(glyph),
        .glyphSize = Style::fontSizeBody * scale,
        .variant = ButtonVariant::Ghost,
        .minWidth = kNotificationActionButtonSize * scale,
        .minHeight = kNotificationActionButtonSize * scale,
        .padding = Style::spaceXs * scale,
        .styleRadius = Style::radiusMd,
        .styleRadiusScale = scale,
    });
  }

} // namespace

float measureNotificationRow(
    Renderer& renderer, const NotificationDisplayItem& item, const NotificationHistoryEntry& entry, float scale,
    float width, bool expanded, bool showHistoryActions
) {
  return measureNotificationCard(renderer, item, entry, scale, width, expanded, showHistoryActions).height;
}

NotificationHistoryRow::NotificationHistoryRow(float scale, float fillOpacity)
    : m_scale(scale), m_fillOpacity(fillOpacity) {
  setDirection(FlexDirection::Vertical);
  setAlign(FlexAlign::Stretch);
  setFillWidth(true);
  setPadding(0.0F);

  m_card = static_cast<Flex*>(addChild(
      ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceSm * scale,
          .fillWidth = true,
      })
  ));
  applySectionCardStyle(*m_card, scale);
  m_card->clearFill();

  auto* header = static_cast<Flex*>(m_card->addChild(
      ui::row({
          .align = FlexAlign::Center,
          .justify = FlexJustify::SpaceBetween,
          .gap = Style::spaceSm * scale,
      })
  ));

  auto* leftCluster = static_cast<Flex*>(header->addChild(
      ui::row({
          .align = FlexAlign::Center,
          .gap = Style::spaceSm * scale,
          .flexGrow = 1.0F,
      })
  ));

  m_iconSlot = static_cast<Box*>(leftCluster->addChild(
      ui::box({
          .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
          .radius = notificationIconRadius(kHistoryIconSize, scale),
          .width = kHistoryIconSize * scale,
          .height = kHistoryIconSize * scale,
      })
  ));

  m_image = static_cast<Image*>(m_iconSlot->addChild(
      ui::image({
          .visible = false,
      })
  ));
  m_image->setAsyncReadyCallback([this] {
    if (m_image->loadState() == ImageLoadState::Failed && m_imageKind == ImageKind::File && m_renderer != nullptr) {
      showFallbackIcon(*m_renderer);
    }
    PanelManager::instance().requestRedraw();
  });

  m_fallback = static_cast<Glyph*>(m_iconSlot->addChild(
      ui::glyph({
          .glyph = "bell",
          .visible = false,
      })
  ));

  m_meta = static_cast<Label*>(leftCluster->addChild(
      ui::label({
          .font = {.size = Style::fontSizeMini * scale},
      })
  ));

  auto* headerActions = static_cast<Flex*>(header->addChild(
      ui::row({
          .align = FlexAlign::Center,
          .gap = Style::spaceXs * scale,
      })
  ));

  m_expand = static_cast<Button*>(headerActions->addChild(makeActionButton("chevron-down", scale)));
  m_dismiss = static_cast<Button*>(headerActions->addChild(makeActionButton("close", scale)));

  const auto secondary = colorSpecFromRole(ColorRole::OnSurfaceVariant);
  m_card->addChild(
      ui::column(
          {.out = &m_text, .align = FlexAlign::Stretch},
          ui::label({.out = &m_summary, .font = {.size = Style::fontSizeBody * scale, .weight = FontWeight::Bold}}),
          ui::label({.out = &m_site, .font = {.size = Style::fontSizeCaption * scale}, .color = secondary}),
          ui::label({.out = &m_body, .font = {.size = Style::fontSizeBody * scale}, .color = secondary})
      )
  );

  m_actionsRow = static_cast<Flex*>(m_card->addChild(
      ui::column({
          .align = FlexAlign::Stretch,
          .gap = Style::spaceXs * scale,
          .fillWidth = true,
          .visible = false,
      })
  ));

  m_badge = static_cast<Flex*>(leftCluster->addChild(
      ui::row({
          .align = FlexAlign::Center,
          .paddingV = kGroupBadgePaddingV * scale,
          .paddingH = Style::spaceXs * scale,
          .fill = colorSpecFromRole(ColorRole::TertiaryContainer),
          .styleRadius = Style::radiusSm,
          .styleRadiusScale = scale,
          .visible = false,
      })
  ));

  m_badgeLabel = static_cast<Label*>(m_badge->addChild(
      ui::label({
          .font = {.size = kBadgeFontSize * scale, .weight = FontWeight::Bold},
          .color = colorSpecFromRole(ColorRole::OnTertiaryContainer),
      })
  ));
}

void NotificationHistoryRow::startExit(std::uint64_t key, std::function<void()> onFinished) {
  resetExit();
  auto* animations = animationManager();
  if (animations == nullptr) {
    if (onFinished) {
      onFinished();
    }
    return;
  }

  m_exitActive = true;
  m_exitKey = key;
  m_exitFinished = std::move(onFinished);
  setHitTestVisible(false);

  const float distance = std::max(width(), 120.0F * m_scale);
  m_exitAnimId = animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animNormal), Easing::EaseInOutQuad,
      [this, distance](float progress) {
        setTranslate(distance * progress, 0.0F);
        setOpacity(1.0F - progress);
        PanelManager::instance().requestRedraw();
      },
      [this] {
        m_exitAnimId = 0;
        if (auto finished = std::move(m_exitFinished)) {
          finished();
        }
      },
      this
  );
  PanelManager::instance().requestFrameTick();
}

void NotificationHistoryRow::finishExit() {
  auto finished = std::move(m_exitFinished);
  resetExit();
  if (finished) {
    finished();
  }
}

void NotificationHistoryRow::resetExit() {
  if (m_exitAnimId != 0) {
    if (auto* animations = animationManager(); animations != nullptr) {
      animations->cancel(m_exitAnimId);
    }
    m_exitAnimId = 0;
  }
  m_exitActive = false;
  m_exitKey = 0;
  m_exitFinished = nullptr;
  setTranslate(0.0F, 0.0F);
  setOpacity(1.0F);
  setHitTestVisible(true);
}

void NotificationHistoryRow::bind(
    Renderer& renderer, const NotificationDisplayItem& item, const NotificationHistoryEntry& entry, float width,
    bool expanded, bool showHistoryActions, IconResolver& iconResolver, std::optional<ColorSpec> iconTint,
    std::function<void()> onToggleExpanded, std::function<void()> onRemove,
    const std::function<void(uint32_t, const std::string&)>& onAction
) {
  const NotificationCardMetrics metrics =
      measureNotificationCard(renderer, item, entry, m_scale, width, expanded, showHistoryActions);
  setMinWidth(width);
  setSize(width, metrics.height);

  const float childIndent =
      (item.kind == NotificationDisplayItemKind::GroupChild) ? (kGroupChildIndent * m_scale) : 0.0F;
  setPadding(0.0F, 0.0F, 0.0F, childIndent);

  if (item.kind == NotificationDisplayItemKind::GroupHeader) {
    m_card->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh, m_fillOpacity));
    m_iconSlot->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh, m_fillOpacity));
  } else {
    m_card->clearFill();
    m_iconSlot->setFill(colorSpecFromRole(ColorRole::SurfaceContainer, m_fillOpacity));
  }

  const float iconPx = kHistoryIconSize * m_scale;
  m_iconSlot->setSize(iconPx, iconPx);

  const bool header = item.kind == NotificationDisplayItemKind::GroupHeader;
  const bool group = header || item.kind == NotificationDisplayItemKind::CollapsedGroup;
  const bool appIcon = group || (entry.notification.iconIsAppIcon && !entry.notification.imageData);
  m_image->setAppIconColorization(appIcon ? iconTint : std::nullopt);
  bindIcon(renderer, entry, iconResolver, group);

  m_badge->setVisible(group);
  m_badge->setParticipatesInLayout(group);
  if (group) {
    m_badgeLabel->setText(std::to_string(item.totalCount));
    m_badgeLabel->measure(renderer);
  }
  m_meta->setText(metrics.metaLine);

  m_meta->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
  m_meta->setMaxWidth(metrics.metaTextWidth);
  m_meta->measure(renderer);

  m_expand->setVisible(metrics.canExpand);
  m_expand->setEnabled(metrics.canExpand);
  m_expand->setGlyph(metrics.expanded ? "chevron-up" : "chevron-down");
  m_expand->setOnClick(std::move(onToggleExpanded));

  if (item.kind == NotificationDisplayItemKind::CollapsedGroup) {
    m_expand->setTooltip(i18n::tr("control-center.notifications.expand-group"));
    m_dismiss->setTooltip(i18n::tr("control-center.notifications.dismiss-group"));
  } else if (item.kind == NotificationDisplayItemKind::GroupHeader) {
    m_expand->setTooltip(i18n::tr("control-center.notifications.collapse-group"));
    m_dismiss->setTooltip(i18n::tr("control-center.notifications.dismiss-group"));
  } else {
    m_expand->setTooltip(
        i18n::tr(metrics.expanded ? "control-center.notifications.collapse" : "control-center.notifications.expand")
    );
    m_dismiss->setTooltip(i18n::tr("control-center.notifications.dismiss"));
  }

  m_dismiss->setOnClick(std::move(onRemove));

  m_text->setVisible(!header);
  m_text->setGap(metrics.textGap);
  const auto bindLine = [&](Label* label, std::string_view text, int maxLines) {
    label->setVisible(!text.empty());
    label->setText(text);
    label->setMaxWidth(metrics.cardTextWidth);
    label->setMaxLines(maxLines);
    if (!text.empty()) {
      label->measure(renderer);
    }
  };
  bindLine(m_summary, metrics.text.summary, metrics.expanded ? kExpandedMaxLines : kSummaryMaxLines);
  bindLine(m_site, metrics.text.site, 1);
  bindLine(m_body, metrics.text.body, metrics.expanded ? kExpandedMaxLines : kBodyMaxLines);

  while (!m_actionsRow->children().empty()) {
    m_actionsRow->removeChild(m_actionsRow->children().back().get());
  }
  m_actionsRow->setVisible(false);
  if (item.kind != NotificationDisplayItemKind::GroupHeader
      && showHistoryActions
      && !entry.notification.actions.empty()) {
    populateHistoryActions(renderer, *m_actionsRow, entry.notification, metrics.cardTextWidth, m_scale, onAction);
    m_actionsRow->setVisible(!m_actionsRow->children().empty());
  }
}

void NotificationHistoryRow::showFallbackIcon(Renderer& renderer) {
  if (m_imageKind != ImageKind::None) {
    m_image->clear(renderer);
  }
  m_imageKind = ImageKind::None;
  m_rawImageKey = 0;
  m_image->setVisible(false);

  const float iconPx = kHistoryIconSize * m_scale;
  m_fallback->setGlyph("bell");
  m_fallback->setGlyphSize(kRowGlyphSize * m_scale);
  m_fallback->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
  m_fallback->measure(renderer);
  m_fallback->setPosition(
      std::round((iconPx - m_fallback->width()) * 0.5F), std::round((iconPx - m_fallback->height()) * 0.5F)
  );
  m_fallback->setVisible(true);
}

void NotificationHistoryRow::bindIcon(
    Renderer& renderer, const NotificationHistoryEntry& entry, IconResolver& iconResolver, bool group
) {
  m_renderer = &renderer;
  const float iconPx = kHistoryIconSize * m_scale;
  const float iconRadius = notificationIconRadius(iconPx, m_scale);
  m_iconSlot->setRadius(iconRadius);
  m_image->setSize(iconPx, iconPx);
  m_image->setPosition(0.0F, 0.0F);
  m_image->setRadius(iconRadius);
  m_image->setFit(ImageFit::Cover);

  const int targetSize = static_cast<int>(std::round(iconPx));
  if (!group && entry.notification.imageData.has_value()) {
    const auto& image = *entry.notification.imageData;
    if (image.width > 0 && image.height > 0 && !image.data.empty()) {
      const bool validImageMetadata = image.bitsPerSample == 8
          && ((image.channels == 4 && image.hasAlpha) || (image.channels == 3 && !image.hasAlpha));
      const PixmapFormat format = image.channels == 3 ? PixmapFormat::RGB : PixmapFormat::RGBA;
      const std::uint64_t key = rawImageKey(entry);
      bool ready = m_imageKind == ImageKind::Raw && m_rawImageKey == key && m_image->hasImage();
      if (!ready && validImageMetadata) {
        ready = m_image->setSourceRaw(
            renderer, image.data.data(), image.data.size(), image.width, image.height, image.rowStride, format, true
        );
      }
      if (ready) {
        m_imageKind = ImageKind::Raw;
        m_rawImageKey = key;
        m_image->setVisible(true);
        m_fallback->setVisible(false);
        return;
      }
    }
  }

  std::string iconPath;
  if (group) {
    iconPath = iconResolver.resolve(notificationGroupIcon(entry.notification), targetSize);
  } else if (const auto& icon = entry.notification.icon) {
    iconPath = iconResolver.resolveImage(*icon, targetSize, xdg_paths::notificationIconCacheDir());
  }
  if (!iconPath.empty()) {
    m_image->setSourceFile(renderer, iconPath, {.targetSize = targetSize});
    // Keep the image while it loads; the ready callback swaps in the fallback if the decode fails.
    if (m_image->loadState() != ImageLoadState::Failed) {
      m_imageKind = ImageKind::File;
      m_rawImageKey = 0;
      m_image->setVisible(true);
      m_fallback->setVisible(false);
      return;
    }
  }

  showFallbackIcon(renderer);
}
