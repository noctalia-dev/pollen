#include "shell/bar/widgets/tray_widget.h"

#include "config/config_service.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "dbus/tray/tray_service.h"
#include "icons/icon_theme_path_index.h"
#include "render/animation/animation_manager.h"
#include "render/core/texture_manager.h"
#include "render/scene/input_area.h"
#include "render/scene/node.h"
#include "render/text/glyph_registry.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/tray/tray_identifier.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

  constexpr Logger kLog("tray");

  bool isSvgPath(std::string_view path) { return path.ends_with(".svg") || path.ends_with(".SVG"); }

  std::pair<std::int32_t, std::int32_t> trayPointerCoords(const InputArea& area, const InputArea::PointerData& data) {
    float absX = 0.0F;
    float absY = 0.0F;
    Node::absolutePosition(&area, absX, absY);
    return {
        static_cast<std::int32_t>(std::lround(absX + data.localX)),
        static_cast<std::int32_t>(std::lround(absY + data.localY)),
    };
  }

} // namespace

TrayWidget::TrayWidget(ConfigService& config, TrayService* tray, Options options)
    : m_config(config), m_tray(tray), m_hiddenItems(std::move(options.hiddenItems)),
      m_pinnedItems(std::move(options.pinnedItems)), m_hidePassive(options.hidePassive),
      m_colorizeIcons(options.colorizeIcons), m_drawerMode(options.drawerMode), m_glyph(std::move(options.glyph)),
      m_glyphPosition(options.glyphPosition), m_itemActivated(std::move(options.itemActivated)),
      m_barPosition(std::move(options.barPosition)), m_panelGridMode(options.panelGridMode),
      m_panelGridColumns(std::clamp<std::size_t>(options.panelGridColumns, 1U, 5U)),
      m_inlineEntryGap(std::max(0.0F, options.inlineEntryGap)), m_matchAdjacentSpacing(options.matchAdjacentSpacing),
      m_customItemSize(options.customItemSize), m_iconOverrideBlacklist(std::move(options.iconOverrideBlacklist)),
      m_iconType(options.iconType) {
  setPeek(options.peek && !m_drawerMode && !m_panelGridMode, options.peekDelayMs);
  auto normalizeTokens = [](std::vector<std::string>& tokens) {
    std::vector<std::string> normalized;
    normalized.reserve(tokens.size());
    for (const auto& token : tokens) {
      for (const auto& variant : status_icons::identifierVariants(token)) {
        if (!std::ranges::contains(normalized, variant)) {
          normalized.push_back(variant);
        }
      }
    }
    tokens = std::move(normalized);
  };
  normalizeTokens(m_hiddenItems);
  normalizeTokens(m_pinnedItems);
  m_themePathIndexListener = status_icons::ThemePathIconStore::instance().addListener([this] {
    m_rebuildPending = true;
    requestUpdate();
  });
}

float TrayWidget::resolvedInlineEntryGap() const {
  if (!m_matchAdjacentSpacing) {
    return m_inlineEntryGap;
  }
  const auto& cap = barCapsuleSpec();
  const float pad = cap.enabled ? cap.padding * m_contentScale : 0.0F;
  return m_inlineEntryGap + 2.0F * pad;
}

void TrayWidget::setColorizeIcons(bool enabled) {
  if (m_colorizeIcons == enabled) {
    return;
  }
  m_colorizeIcons = enabled;
  m_appIconColorizeDirty = true;
  requestUpdate();
}

std::optional<ColorSpec> TrayWidget::currentAppIconColorizeTint() const {
  return effectiveShellAppIconColorizationTint(m_config.config().shell, m_colorizeIcons);
}

void TrayWidget::refreshAppIconColorization(Renderer& renderer) {
  (void)renderer;
  const auto tint = currentAppIconColorizeTint();
  for (Image* image : m_colorizedAppIcons) {
    if (image != nullptr) {
      image->setAppIconColorization(tint);
    }
  }
}

void TrayWidget::create() {
  m_paletteConn = paletteChanged().connect([this] {
    m_appIconColorizeDirty = true;
    requestUpdate();
  });
  m_appIconColorizeConn = shellAppIconColorizationChanged().connect([this] {
    m_rebuildPending = true;
    requestUpdate();
  });

  auto container = ui::flex(
      m_panelGridMode ? FlexDirection::Vertical : FlexDirection::Horizontal,
      {
          .out = &m_container,
          .align = m_panelGridMode ? FlexAlign::Start : FlexAlign::Center,
          .justify = m_panelGridMode ? std::optional<FlexJustify>{} : std::optional<FlexJustify>{FlexJustify::Start},
          .gap = resolvedInlineEntryGap(),
      }
  );

  if (peekEnabled()) {
    auto area = ui::inputArea({});
    area->setAcceptedButtons(0);
    area->addChild(
        ui::glyph({
            .out = &m_peekGlyph,
            .glyph = std::string(resolvedGlyph()),
            .glyphSize = Style::baseGlyphSize * m_contentScale,
            .color = widgetIconColorOr(colorSpecFromRole(ColorRole::OnSurface)),
        })
    );
    area->addChild(std::move(container));
    setRoot(std::move(area));
  } else {
    setRoot(std::move(container));
  }
}

void TrayWidget::doLayout(Renderer& renderer, float containerWidth, float containerHeight) {
  if (m_container == nullptr) {
    return;
  }
  if (m_panelGridMode) {
    syncState();
    if (m_rebuildPending) {
      rebuild(renderer);
      m_rebuildPending = false;
    }
    m_container->setGap(resolvedInlineEntryGap());
    m_container->layout(renderer);
    layoutHoverOverlays();
    return;
  }
  const bool vertical = containerHeight > containerWidth;
  if (vertical != m_isVertical) {
    m_isVertical = vertical;
    m_container->setDirection(m_isVertical ? FlexDirection::Vertical : FlexDirection::Horizontal);
  }
  syncState();
  if (containerHeight > 0.0F && std::abs(containerHeight - m_contentHeight) > 0.5F) {
    m_contentHeight = containerHeight;
    m_rebuildPending = true;
  }
  if (m_rebuildPending) {
    rebuild(renderer);
    m_rebuildPending = false;
  }
  if (m_appIconColorizeDirty) {
    refreshAppIconColorization(renderer);
    m_appIconColorizeDirty = false;
  }

  m_container->setGap(resolvedInlineEntryGap());
  m_container->layout(renderer);
  if (m_peekGlyph != nullptr) {
    m_peekGlyph->setGlyph(resolvedGlyph());
    m_peekGlyph->setGlyphSize(m_customItemSize.value_or(Style::baseGlyphSize) * m_contentScale);
    m_peekGlyph->setColor(widgetIconColorOr(colorSpecFromRole(ColorRole::OnSurface)));
    m_peekGlyph->measure(renderer);
    m_peekGlyph->setVisible(m_container->visible());
    root()->setVisible(m_container->visible());
    layoutGlyphValue({
        .glyph = m_peekGlyph,
        .value = m_container,
        .glyphPosition = m_glyphPosition,
        .vertical = m_isVertical,
        .horizontalGap = resolvedInlineEntryGap(),
        .verticalGap = resolvedInlineEntryGap(),
    });
  }
  layoutHoverOverlays();
}

void TrayWidget::doUpdate(Renderer& renderer) {
  syncState();
  if (m_rebuildPending) {
    rebuild(renderer);
    m_rebuildPending = false;
  }
  if (m_appIconColorizeDirty) {
    refreshAppIconColorization(renderer);
    m_appIconColorizeDirty = false;
  }
}

void TrayWidget::syncState() {
  const bool iconsChanged = m_iconState.update(AppIconSource::DESKTOP);
  auto next = m_tray ? m_tray->items() : std::vector<TrayItemInfo>{};
  if (!iconsChanged && next == m_items) {
    return;
  }
  m_items = std::move(next);
  m_rebuildPending = true;
  if (root() != nullptr) {
    root()->markLayoutDirty();
  }
  requestRedraw();
}

void TrayWidget::rebuild(Renderer& renderer) {
  uiAssertNotRendering("TrayWidget::rebuild");
  if (m_container == nullptr) {
    return;
  }

  for (auto* image : m_loadedImages) {
    if (image != nullptr) {
      image->clear(renderer);
    }
  }
  m_loadedImages.clear();
  m_colorizedAppIcons.clear();

  clearHoverOverlays();

  // Keep each item's InputArea across rebuilds: animated icons rebuild faster than a click, and fresh
  // areas would drop hover and press capture.
  std::unordered_map<std::string, std::unique_ptr<Node>> reusableAreas;
  for (auto& [id, area] : m_itemAreas) {
    if (area->parent() != nullptr) {
      reusableAreas.emplace(id, area->parent()->removeChild(area));
    }
  }
  m_itemAreas.clear();
  std::unique_ptr<Node> reusableTrigger;
  if (m_drawerTrigger != nullptr && m_drawerTrigger->parent() != nullptr) {
    reusableTrigger = m_drawerTrigger->parent()->removeChild(m_drawerTrigger);
  }

  while (!m_container->children().empty()) {
    m_container->removeChild(m_container->children().back().get());
  }

  auto attachHover = [this](InputArea& area, float size) {
    if (!barCapsuleSpec().hoverHighlight) {
      return;
    }

    Box* hoverBoxPtr = nullptr;
    ColorSpec hoverFill = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface));
    hoverFill.alpha = area.hovered() ? 0.1F : 0.0F;
    const float padding = barCapsuleSpec().padding * m_contentScale;
    const float boxSize = size + padding * 2.0F;

    auto hoverBox = ui::box({
        .out = &hoverBoxPtr,
        .fill = hoverFill,
        .radius = resolvedBarCapsuleRadius(boxSize, boxSize),
        .width = boxSize,
        .height = boxSize,
        .configure = [](Box& box) {
          box.setZIndex(-1);
          box.setHitTestVisible(false);
        },
    });

    // Peek clips item highlights together with the icons.
    if (m_hoverOverlayParent != nullptr && !peekEnabled()) {
      m_hoverOverlayParent->addChild(std::move(hoverBox));
      m_hoverOverlays.push_back({.area = &area, .box = hoverBoxPtr, .padding = padding});
    } else {
      hoverBoxPtr->setPosition(-padding, -padding);
      area.addChild(std::move(hoverBox));
    }

    auto progress = std::make_shared<float>(area.hovered() ? 1.0F : 0.0F);
    area.setOnEnter([this, hoverBoxPtr, progress](const InputArea::PointerData&) {
      if (m_animations == nullptr) {
        return;
      }
      m_animations->cancelForOwner(hoverBoxPtr);
      const ColorSpec fill = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface));
      m_animations->animate(
          *progress, 1.0F, Style::animFast, Easing::EaseOutCubic,
          [this, hoverBoxPtr, fill, progress](float p) {
            *progress = p;
            hoverBoxPtr->setVisible(p > 0.001F);
            ColorSpec c = fill;
            c.alpha = 0.1F * p;
            hoverBoxPtr->setFill(c);
            requestRedraw();
          },
          {}, hoverBoxPtr
      );
      requestFrameTick();
    });

    area.setOnLeave([this, hoverBoxPtr, progress] {
      if (m_animations == nullptr) {
        return;
      }
      m_animations->cancelForOwner(hoverBoxPtr);
      const ColorSpec fill = widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface));
      m_animations->animate(
          *progress, 0.0F, Style::animFast, Easing::EaseOutCubic,
          [this, hoverBoxPtr, fill, progress](float p) {
            *progress = p;
            hoverBoxPtr->setVisible(p > 0.001F);
            ColorSpec c = fill;
            c.alpha = 0.1F * p;
            hoverBoxPtr->setFill(c);
            requestRedraw();
          },
          {}, hoverBoxPtr
      );
      requestFrameTick();
    });
  };

  std::unique_ptr<Node> triggerArea;
  if (m_drawerMode) {
    m_drawerTrigger = nullptr;
    bool hasDrawerItems = false;
    for (const auto& item : m_items) {
      if ((m_hidePassive && tray::isPassiveStatus(item)) || isHiddenItem(item) || isPinnedItem(item)) {
        continue;
      }
      hasDrawerItems = true;
      break;
    }
    if (hasDrawerItems) {
      const float itemSize = m_customItemSize.value_or(Style::baseGlyphSize) * m_contentScale;
      // Keep the trigger's InputArea across rebuilds so hover and press capture survive icon updates.
      InputArea* triggerPtr = nullptr;
      if (reusableTrigger != nullptr) {
        triggerArea = std::move(reusableTrigger);
        triggerPtr = static_cast<InputArea*>(triggerArea.get());
        while (!triggerPtr->children().empty()) {
          triggerPtr->removeChild(triggerPtr->children().back().get());
        }
      } else {
        auto fresh = ui::inputArea({});
        triggerPtr = fresh.get();
        triggerArea = std::move(fresh);
      }
      m_drawerTrigger = triggerPtr;
      triggerPtr->setSize(itemSize, itemSize);
      triggerPtr->setOnClick([this, triggerPtr](const InputArea::PointerData& data) {
        if (data.button == BTN_LEFT) {
          float ax = 0.0F;
          float ay = 0.0F;
          Node::absolutePosition(triggerPtr, ax, ay);
          // Open below / away from the bar edge relative to the tray button center.
          const float centerX = ax + triggerPtr->width() * 0.5F;
          const float centerY = ay + triggerPtr->height() * 0.5F;
          float anchorX = centerX;
          float anchorY = centerY;
          if (m_barPosition == "top") {
            anchorY += triggerPtr->height() * 0.5F + Style::spaceXs * m_contentScale;
          } else if (m_barPosition == "bottom") {
            anchorY -= triggerPtr->height() * 0.5F + Style::spaceXs * m_contentScale;
          } else if (m_barPosition == "left") {
            anchorX += triggerPtr->width() * 0.5F + Style::spaceXs * m_contentScale;
          } else if (m_barPosition == "right") {
            anchorX -= triggerPtr->width() * 0.5F + Style::spaceXs * m_contentScale;
          }
          requestPanelToggle("tray-drawer", configName(), anchorX, anchorY);
        }
      });
      auto glyph = ui::glyph({
          .glyph = std::string(resolvedGlyph()),
          .glyphSize = itemSize,
          .color = widgetIconColorOr(colorSpecFromRole(ColorRole::OnSurface)),
      });
      glyph->measure(renderer);
      glyph->setPosition(
          std::round((itemSize - glyph->width()) * 0.5F), std::round((itemSize - glyph->height()) * 0.5F)
      );
      triggerArea->addChild(std::move(glyph));
      attachHover(*triggerPtr, itemSize);
      if (m_glyphPosition == GlyphPosition::Before) {
        m_container->addChild(std::move(triggerArea));
      }
    }
  }

  // A file icon still loading counts as shown; if its decode fails, the next rebuild settles it as Failed right away
  // and falls back to the pixmap or glyph.
  const auto rebuildOnFailedLoad = [this](Image& image) {
    image.setAsyncReadyCallback([this, imagePtr = &image] {
      if (imagePtr->loadState() == ImageLoadState::Failed) {
        m_rebuildPending = true;
        if (root() != nullptr) {
          root()->markLayoutDirty();
        }
      }
      requestRedraw();
    });
  };

  Flex* gridRow = nullptr;
  std::size_t gridCol = 0;
  for (const auto& item : m_items) {
    if ((m_hidePassive && tray::isPassiveStatus(item)) || isHiddenItem(item)) {
      continue;
    }
    if (m_drawerMode && !isPinnedItem(item)) {
      continue;
    }
    if (m_panelGridMode && isPinnedItem(item)) {
      continue;
    }
    const float itemSize = m_customItemSize.value_or(Style::baseGlyphSize) * m_contentScale;
    const float iconSize = itemSize;
    const int iconResolveSize = std::max(32, static_cast<int>(std::round(iconSize * 2.0F)));

    const auto icon = iconForStatus(item, std::max(1, static_cast<int>(std::round(iconSize))), iconResolveSize);
    const auto& iconPath = icon.path;

    std::unique_ptr<Node> iconNode;
    float iconW = iconSize;
    float iconH = iconSize;

    if (!iconPath.empty()) {
      auto image = ui::image({
          .fit = ImageFit::Contain,
          .width = iconSize,
          .height = iconSize,
      });
      const bool symbolicPath = icon.symbolic;
      const auto appIconTint = currentAppIconColorizeTint();
      if (!symbolicPath && appIconTint.has_value()) {
        image->setAppIconColorization(appIconTint);
      }
      const Color symbolicColor = resolveColorSpec(widgetIconColorOr(colorSpecFromRole(ColorRole::OnSurface)));
      const bool symbolicSvg = symbolicPath && isSvgPath(iconPath);
      image->setSourceFile(
          renderer, iconPath,
          {
              .targetSize = static_cast<int>(std::round(iconSize)),
              .mipmap = true,
              .symbolicColor = symbolicSvg ? std::optional<Color>(symbolicColor) : std::nullopt,
          }
      );

      if (image->loadState() != ImageLoadState::Failed) {
        if (symbolicPath && !symbolicSvg) {
          image->setTint(symbolicColor);
        }
        if (image->loadState() == ImageLoadState::Loading) {
          rebuildOnFailedLoad(*image);
        }
        iconW = iconSize;
        iconH = iconSize;
        m_loadedImages.push_back(image.get());
        if (appIconTint.has_value() && !symbolicPath) {
          m_colorizedAppIcons.push_back(image.get());
        }
        iconNode = std::move(image);
      } else {
        kLog.debug("tray widget icon id={} source=file path={} failed-to-load", item.id, iconPath);
      }
    }

    if (iconNode == nullptr) {
      const auto& pixmap =
          item.needsAttention && !item.attentionArgb32.empty() ? item.attentionArgb32 : item.iconArgb32;
      const std::int32_t pixmapW =
          item.needsAttention && !item.attentionArgb32.empty() ? item.attentionWidth : item.iconWidth;
      const std::int32_t pixmapH =
          item.needsAttention && !item.attentionArgb32.empty() ? item.attentionHeight : item.iconHeight;

      if (!pixmap.empty() && pixmapW > 0 && pixmapH > 0) {
        auto image = ui::image({
            .fit = ImageFit::Contain,
            .width = iconSize,
            .height = iconSize,
        });
        const auto pixmapTint = currentAppIconColorizeTint();
        if (pixmapTint.has_value()) {
          image->setAppIconColorization(pixmapTint);
        }
        if (image->setSourceRaw(
                renderer, pixmap.data(), pixmap.size(), pixmapW, pixmapH, 0, PixmapFormat::ARGB, true
            )) {
          iconW = iconSize;
          iconH = iconSize;
          m_loadedImages.push_back(image.get());
          if (pixmapTint.has_value()) {
            m_colorizedAppIcons.push_back(image.get());
          }
          iconNode = std::move(image);
        } else {
          kLog.debug("tray widget icon id={} source=pixmap size={}x{} failed-to-load", item.id, pixmapW, pixmapH);
        }
      }
    }

    std::unique_ptr<Node> overlayNode;
    float overlayW = iconSize;
    float overlayH = iconSize;
    if (!item.needsAttention) {
      const auto overlayPath =
          m_iconResolver.resolveStatusOverlay(item.iconThemePath, item.overlayIconName, iconResolveSize);
      if (!overlayPath.empty()) {
        auto overlayImage = ui::image({
            .fit = ImageFit::Contain,
            .width = iconSize,
            .height = iconSize,
        });
        overlayImage->setSourceFile(
            renderer, overlayPath, {.targetSize = static_cast<int>(std::round(iconSize)), .mipmap = true}
        );
        if (overlayImage->loadState() != ImageLoadState::Failed) {
          if (overlayImage->loadState() == ImageLoadState::Loading) {
            rebuildOnFailedLoad(*overlayImage);
          }
          overlayW = iconSize;
          overlayH = iconSize;
          m_loadedImages.push_back(overlayImage.get());
          overlayNode = std::move(overlayImage);
        }
      }

      if (overlayNode == nullptr && !item.overlayArgb32.empty() && item.overlayWidth > 0 && item.overlayHeight > 0) {
        auto overlayImage = ui::image({
            .fit = ImageFit::Contain,
            .width = iconSize,
            .height = iconSize,
        });
        if (overlayImage->setSourceRaw(
                renderer, item.overlayArgb32.data(), item.overlayArgb32.size(), item.overlayWidth, item.overlayHeight,
                0, PixmapFormat::ARGB, true
            )) {
          overlayW = iconSize;
          overlayH = iconSize;
          m_loadedImages.push_back(overlayImage.get());
          overlayNode = std::move(overlayImage);
        }
      }
    }

    if (iconNode == nullptr) {
      const std::string fallback = iconForItem(item);
      auto glyph = ui::glyph({
          .glyph = fallback,
          .glyphSize = iconSize,
          .color = item.needsAttention ? colorSpecFromRole(ColorRole::Error)
                                       : widgetIconColorOr(colorSpecFromRole(ColorRole::OnSurface)),
      });
      glyph->measure(renderer);
      iconW = glyph->width();
      iconH = glyph->height();
      iconNode = std::move(glyph);
    }

    if (overlayNode != nullptr && iconNode != nullptr) {
      auto stack = ui::node({});
      stack->setSize(itemSize, itemSize);
      iconNode->setPosition(std::round((itemSize - iconW) * 0.5F), std::round((itemSize - iconH) * 0.5F));
      overlayNode->setPosition(std::round((itemSize - overlayW) * 0.5F), std::round((itemSize - overlayH) * 0.5F));
      stack->addChild(std::move(iconNode));
      stack->addChild(std::move(overlayNode));
      iconNode = std::move(stack);
      iconW = itemSize;
      iconH = itemSize;
    }

    // Wrap icon in InputArea for click handling
    std::unique_ptr<Node> areaNode;
    InputArea* areaPtr = nullptr;
    if (auto reusable = reusableAreas.find(item.id); reusable != reusableAreas.end()) {
      areaNode = std::move(reusable->second);
      reusableAreas.erase(reusable);
      areaPtr = static_cast<InputArea*>(areaNode.get());
      while (!areaPtr->children().empty()) {
        areaPtr->removeChild(areaPtr->children().back().get());
      }
    } else {
      auto fresh = ui::inputArea({});
      areaPtr = fresh.get();
      areaNode = std::move(fresh);
    }
    m_itemAreas[item.id] = areaPtr;
    areaPtr->setSize(itemSize, itemSize);
    iconNode->setPosition(std::round((itemSize - iconW) * 0.5F), std::round((itemSize - iconH) * 0.5F));
    auto itemId = item.id;
    areaPtr->setAcceptedButtons(InputArea::buttonMask({BTN_LEFT, BTN_RIGHT}));
    areaPtr->setOnClick([this, itemId, areaPtr](const InputArea::PointerData& data) {
      if (m_tray == nullptr) {
        return;
      }
      const auto [x, y] = trayPointerCoords(*areaPtr, data);
      if (data.button == BTN_LEFT) {
        // Items without Activate (e.g. libayatana-appindicator) answer UnknownMethod and only
        // offer a menu, so open it. Close the drawer only after the reply, because the menu
        // anchors to the surface under the pointer and the deferred activation token minting
        // still needs the drawer surface alive.
        const bool usesMenu = m_tray->itemUsesDBusMenu(itemId);
        auto onReply = [tray = m_tray, itemId, usesMenu, itemActivated = m_itemActivated](bool unknownMethod) {
          if (unknownMethod && usesMenu) {
            tray->requestMenuToggle(itemId);
          } else if (itemActivated) {
            itemActivated();
          }
        };
        if (m_tray->activateItem(itemId, x, y, data.serial, std::move(onReply))) {
          return;
        }
        if (m_itemActivated) {
          m_itemActivated();
        }
      } else if (data.button == BTN_RIGHT) {
        if (m_tray->itemUsesDBusMenu(itemId)) {
          m_tray->requestMenuToggle(itemId);
        } else {
          (void)m_tray->openContextMenu(itemId, x, y);
        }
      }
    });
    areaPtr->addChild(std::move(iconNode));

    attachHover(*areaPtr, itemSize);

    if (m_panelGridMode) {
      if (gridRow == nullptr || gridCol >= m_panelGridColumns) {
        gridRow = static_cast<Flex*>(m_container->addChild(
            ui::row({
                .align = FlexAlign::Center,
                .gap = resolvedInlineEntryGap(),
            })
        ));
        gridCol = 0;
      }
      gridRow->addChild(std::move(areaNode));
      ++gridCol;
    } else {
      m_container->addChild(std::move(areaNode));
    }

    // Touch the tooltip only when its text changed, and only once the area is back in the scene:
    // a change notification re-anchors the shown tooltip, and a detached area has no on-screen position.
    const std::string tooltipText = tray::formatTrayItemTooltip(item);
    const TooltipContent currentTooltip = areaPtr->tooltipContent();
    const auto* currentText = std::get_if<std::string>(&currentTooltip);
    if (tooltipText.empty()) {
      if (areaPtr->hasTooltip()) {
        areaPtr->clearTooltip();
      }
    } else if (currentText == nullptr || *currentText != tooltipText) {
      areaPtr->setTooltip(tooltipText);
    }
  }

  if (triggerArea != nullptr) {
    m_container->addChild(std::move(triggerArea));
  }

  m_container->setVisible(!m_container->children().empty());
}

std::string_view TrayWidget::resolvedGlyph() const {
  if (!m_glyph.empty()) {
    return m_glyph;
  }
  if (m_drawerMode) {
    if (m_barPosition == "bottom") {
      return "chevron-up";
    }
    if (m_barPosition == "left") {
      return "chevron-right";
    }
    if (m_barPosition == "right") {
      return "chevron-left";
    }
    return "chevron-down";
  }
  if (m_isVertical) {
    return m_glyphPosition == GlyphPosition::After ? "chevron-up" : "chevron-down";
  }
  return m_glyphPosition == GlyphPosition::After ? "chevron-left" : "chevron-right";
}

bool TrayWidget::isHiddenItem(const TrayItemInfo& item) const {
  if (m_hiddenItems.empty()) {
    return false;
  }
  return std::ranges::any_of(m_hiddenItems, [&](const auto& needle) {
    return tray::hiddenTokenMatchesItem(needle, item);
  });
}

bool TrayWidget::isPinnedItem(const TrayItemInfo& item) const {
  if (m_pinnedItems.empty()) {
    return false;
  }
  return std::ranges::any_of(m_pinnedItems, [&](const auto& needle) {
    return tray::pinnedTokenMatchesItem(needle, item);
  });
}

bool TrayWidget::isIconOverrideBlacklisted(const TrayItemInfo& item) const {
  if (m_iconOverrideBlacklist.empty()) {
    return false;
  }
  return std::ranges::any_of(m_iconOverrideBlacklist, [&](const auto& needle) {
    return tray::hiddenTokenMatchesItem(needle, item);
  });
}

ResolvedIcon TrayWidget::iconForStatus(const TrayItemInfo& item, int logicalSize, int rasterSize) {
  const bool attention = item.needsAttention && (!item.attentionIconName.empty() || !item.attentionArgb32.empty());
  const auto& name = attention ? item.attentionIconName : item.iconName;
  const auto& pixels = attention ? item.attentionArgb32 : item.iconArgb32;
  const auto type = isIconOverrideBlacklisted(item) ? TrayIconType::Default : m_iconType;
  const bool hasPixmap = !pixels.empty();
  const auto hints = type != TrayIconType::Default || (!hasPixmap && status_icons::looksGenericStatusItemName(name))
      ? tray::pinMatchCandidates(item)
      : std::vector<std::string>{};
  return m_iconResolver.resolveStatusIcon(
      {.name = name, .themePath = item.iconThemePath, .appHints = hints, .type = type, .hasPixmap = hasPixmap},
      logicalSize, rasterSize
  );
}

std::string TrayWidget::iconForItem(const TrayItemInfo& item) const {
  std::string preferred =
      item.needsAttention && !item.attentionIconName.empty() ? item.attentionIconName : item.iconName;
  if (!preferred.empty() && GlyphRegistry::contains(preferred)) {
    return preferred;
  }
  if (item.needsAttention) {
    return "warning";
  }
  return "menu-2";
}
void TrayWidget::layoutHoverOverlays() {
  if (m_hoverOverlayParent == nullptr || m_hoverOverlays.empty()) {
    return;
  }
  float underlayX = 0.0F;
  float underlayY = 0.0F;
  Node::absolutePosition(m_hoverOverlayParent, underlayX, underlayY);

  for (auto& entry : m_hoverOverlays) {
    if (entry.area == nullptr || entry.box == nullptr) {
      continue;
    }
    float areaX = 0.0F;
    float areaY = 0.0F;
    Node::absolutePosition(entry.area, areaX, areaY);

    const float mainExtent = m_isVertical ? entry.area->height() : entry.area->width();

    const float hoverW = m_isVertical ? m_capsuleCross : mainExtent + 2.0F * entry.padding;
    const float hoverH = m_isVertical ? mainExtent + 2.0F * entry.padding : m_capsuleCross;

    entry.box->setSize(hoverW, hoverH);
    entry.box->setRadius(resolvedBarCapsuleRadius(hoverW, hoverH));

    float boxX = areaX - underlayX;
    float boxY = areaY - underlayY;

    if (m_isVertical) {
      boxX += (entry.area->width() - m_capsuleCross) * 0.5F;
      boxY -= entry.padding;
    } else {
      boxX -= entry.padding;
      boxY += (entry.area->height() - m_capsuleCross) * 0.5F;
    }

    entry.box->setPosition(boxX, boxY);
  }
}

// The hover overlay boxes live in `m_hoverOverlayParent` (an external node that outlives us or is
// wiped by `attachWidgetsToSections` before the next widget batch), and the entries' `area`
// pointers are inside our own scene subtree, which the bar destroys *before* clearing the widget
// vector. Touching either from the destructor is redundant at best and a use-after-free at worst.
TrayWidget::~TrayWidget() { status_icons::ThemePathIconStore::instance().removeListener(m_themePathIndexListener); }

void TrayWidget::clearHoverOverlays() {
  if (m_hoverOverlayParent != nullptr) {
    for (auto& entry : m_hoverOverlays) {
      if (entry.area != nullptr) {
        entry.area->setOnEnter(nullptr);
        entry.area->setOnLeave(nullptr);
      }
      if (entry.box != nullptr) {
        m_hoverOverlayParent->removeChild(entry.box);
      }
    }
  }
  m_hoverOverlays.clear();
}
