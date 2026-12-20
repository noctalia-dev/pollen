#include "shell/bar/widgets/active_window_widget.h"

#include "config/config_service.h"
#include "i18n/i18n.h"
#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "shell/app_icon_colorization_settings.h"
#include "system/internal_app_metadata.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "umbriel/compositor_platform.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <string_view>

ActiveWindowWidget::ActiveWindowWidget(ConfigService& config, CompositorPlatform& platform, const Options& options)
    : m_config(config), m_platform(platform), m_maxWidth(static_cast<float>(options.maxWidth)),
      m_minWidth(static_cast<float>(options.minWidth)), m_iconSize(static_cast<float>(options.iconSize)),
      m_titleScrollMode(options.titleScrollMode), m_displayMode(options.displayMode),
      m_showEmptyLabel(options.showEmptyLabel), m_emptyLabel(StringUtils::trim(options.emptyLabel)),
      m_colorizeIcons(options.colorizeIcons) {}

void ActiveWindowWidget::create() {
  auto rootNode = ui::inputArea({});
  rootNode->setOnEnter([this](const InputArea::PointerData&) {
    applyTitleScrollMode(m_title != nullptr && m_title->visible());
    requestUpdate();
  });
  rootNode->setOnLeave([this] {
    applyTitleScrollMode(m_title != nullptr && m_title->visible());
    requestUpdate();
  });
  m_area = rootNode.get();

  rootNode->addChild(
      ui::image({
          .out = &m_icon,
          .fit = ImageFit::Contain,
          .width = m_iconSize * m_contentScale,
          .height = m_iconSize * m_contentScale,
      })
  );

  rootNode->addChild(
      ui::label({
          .out = &m_title,
          .fontSize = Style::fontSizeBody * fontScale(),
          .fontWeight = labelFontWeight(),
          .fontFamily = labelFontFamily(),
          .color = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)),
          .maxWidth = m_maxWidth * m_contentScale,
          .maxLines = 1,
          .autoScroll = false,
      })
  );

  m_appIconColorizeConn = shellAppIconColorizationChanged().connect([this] {
    m_iconColorizeRefreshPending = true;
    requestUpdate();
  });

  setRoot(std::move(rootNode));
}

void ActiveWindowWidget::doLayout(Renderer& renderer, float containerWidth, float containerHeight) {
  auto* rootNode = root();
  if (rootNode == nullptr || m_icon == nullptr || m_title == nullptr) {
    return;
  }
  syncState(renderer);

  if (!rootNode->visible() || !rootNode->participatesInLayout()) {
    return;
  }

  const bool showingEmptyPlaceholder = m_lastEmptyState && m_showEmptyLabel;
  const bool isVertical = containerHeight > containerWidth;
  const float iconSize = m_iconSize * m_contentScale;
  const float maxLength = std::max(0.0F, m_maxWidth * m_contentScale);
  const float minLength = std::clamp(m_minWidth * m_contentScale, 0.0F, maxLength);
  m_icon->setSize(iconSize, iconSize);

  m_title->setColor(widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)));

  if (isVertical && !showingEmptyPlaceholder) {
    m_title->setVisible(false);
    applyTitleScrollMode(false);
    m_icon->setVisible(true);
    m_icon->setPosition(0.0F, 0.0F);
    rootNode->setSize(m_icon->width(), m_icon->height());
  } else {
    const bool showIcon = !showingEmptyPlaceholder && m_displayMode != ActiveWindowDisplayMode::TextOnly;
    const bool showTitle =
        showingEmptyPlaceholder || (m_displayMode != ActiveWindowDisplayMode::IconOnly && !m_lastTitle.empty());
    m_icon->setVisible(showIcon);
    m_title->setVisible(showTitle);
    applyTitleScrollMode(showTitle);
    const float spacing = showIcon && showTitle ? Style::spaceXs : 0.0F;
    const float iconWidth = showIcon ? m_icon->width() : 0.0F;
    const float labelMaxWidth = showTitle ? std::max(0.0F, maxLength - iconWidth - spacing) : 0.0F;
    m_title->setMaxWidth(labelMaxWidth);
    m_title->measure(renderer);

    const float iconHeight = showIcon ? m_icon->height() : 0.0F;
    const float titleHeight = showTitle ? m_title->height() : 0.0F;
    const float contentHeight = std::max(iconHeight, titleHeight);
    const float iconY = showIcon ? std::round((contentHeight - m_icon->height()) * 0.5F) : 0.0F;
    const float labelY = std::round((contentHeight - m_title->height()) * 0.5F);

    m_icon->setPosition(0.0F, iconY);
    m_title->setPosition(showIcon ? m_icon->width() + spacing : 0.0F, labelY);

    const float contentWidth = showTitle ? m_title->x() + m_title->width() : iconWidth;
    rootNode->setSize(std::clamp(contentWidth, minLength, maxLength), contentHeight);
  }
}

void ActiveWindowWidget::doUpdate(Renderer& renderer) { syncState(renderer); }

void ActiveWindowWidget::syncWidgetVisibility(bool showWidget) {
  if (Node* rootNode = root(); rootNode != nullptr) {
    if (rootNode->visible() != showWidget || rootNode->participatesInLayout() != showWidget) {
      rootNode->setVisible(showWidget);
      rootNode->setParticipatesInLayout(showWidget);
      if (!showWidget) {
        rootNode->setSize(0.0F, 0.0F);
      }
      requestUpdate();
    } else if (!showWidget && (rootNode->width() > 0.0F || rootNode->height() > 0.0F)) {
      rootNode->setSize(0.0F, 0.0F);
    }
  }
}

void ActiveWindowWidget::applyTitleScrollMode(bool titleVisible) {
  if (m_title == nullptr) {
    return;
  }

  const bool shouldScroll = titleVisible
      && (m_titleScrollMode == ActiveWindowTitleScrollMode::Always
          || (m_titleScrollMode == ActiveWindowTitleScrollMode::OnHover && m_area != nullptr && m_area->hovered()));
  m_title->setAutoScroll(shouldScroll);
  m_title->setAutoScrollOnlyWhenHovered(false);
}

void ActiveWindowWidget::syncState(Renderer& renderer) {
  if (m_icon == nullptr || m_title == nullptr) {
    return;
  }

  const bool iconsChanged = m_iconState.update(m_config.config().shell.appIconSource);
  const auto current = m_platform.activeToplevel();

  std::string identifier;
  std::string title;
  std::string appId;
  bool emptyState = false;

  if (!current.has_value()) {
    identifier = {};
    if (m_showEmptyLabel) {
      title = m_emptyLabel.empty() ? i18n::tr("bar.widgets.active-window.no-active-window") : m_emptyLabel;
    }
    appId = {};
    emptyState = true;
  } else {
    identifier = current->identifier;
    title = StringUtils::windowTitleSingleLine(current->title);
    appId = current->appId;
    if (title.empty()) {
      title = appId;
    }
  }

  const bool showWidget = !emptyState || m_showEmptyLabel;
  syncWidgetVisibility(showWidget);
  if (!showWidget) {
    if (!m_iconColorizeRefreshPending && !iconsChanged && emptyState == m_lastEmptyState) {
      return;
    }
    m_iconColorizeRefreshPending = false;
    m_lastIdentifier = std::move(identifier);
    m_lastTitle = {};
    m_lastAppId = {};
    m_lastEmptyState = emptyState;
    m_windowIcon = {};
    m_lastTooltipTitle.clear();
    if (m_area != nullptr) {
      m_area->clearTooltip();
    }
    if (m_icon != nullptr) {
      m_icon->clear(renderer);
    }
    return;
  }

  if (!m_iconColorizeRefreshPending
      && !iconsChanged
      && (!current || current->icon == m_windowIcon)
      && identifier == m_lastIdentifier
      && title == m_lastTitle
      && appId == m_lastAppId
      && emptyState == m_lastEmptyState
      && renderer.renderScale() == m_lastIconRenderScale) {
    return;
  }
  m_iconColorizeRefreshPending = false;

  m_lastIdentifier = std::move(identifier);
  m_lastTitle = title;
  m_lastAppId = appId;
  m_lastEmptyState = emptyState;
  m_lastIconRenderScale = renderer.renderScale();

  const std::string tooltipText = emptyState ? std::string{} : title;
  if (tooltipText != m_lastTooltipTitle) {
    m_lastTooltipTitle = tooltipText;
    if (m_area != nullptr) {
      if (tooltipText.empty()) {
        m_area->clearTooltip();
      } else {
        m_area->setTooltip(tooltipText);
      }
    }
  }

  m_windowIcon = current ? current->icon : ToplevelIcon{};

  m_title->setText(m_lastTitle);
  m_title->setColor(widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)));
  m_title->setVisible(!m_lastTitle.empty());
  applyTitleScrollMode(m_title->visible());
  m_title->measure(renderer);

  m_icon->setAppIconColorization(effectiveShellAppIconColorizationTint(m_config.config().shell, m_colorizeIcons));
  if (emptyState) {
    m_icon->clear(renderer);
  } else {
    const int size = iconTargetSize();
    const auto icon = m_iconResolver.resolveAppIcon(
        {
            .appId = appId,
            .windowIcon = m_windowIcon.name,
            .windowPixels = m_windowIcon.pixels,
            .bundledIcon = internal_apps::iconPathForAppId(appId),
            .source = m_config.config().shell.appIconSource,
        },
        static_cast<int>(std::round(static_cast<float>(size) * std::max(1.0F, m_lastIconRenderScale)))
    );
    m_icon->setSourceAppIcon(renderer, icon, size);
  }

  requestUpdate();
}

int ActiveWindowWidget::iconTargetSize() const noexcept {
  return std::max(1, static_cast<int>(std::round(m_iconSize * m_contentScale)));
}
