#include "shell/tray/tray_drawer_panel.h"

#include "config/config_service.h"
#include "dbus/tray/tray_service.h"
#include "shell/panel/panel_manager.h"
#include "shell/tray/tray_identifier.h"

#include <algorithm>
#include <vector>

TrayDrawerPanel::TrayDrawerPanel(TrayService* tray, ConfigService* config) : m_tray(tray), m_config(config) {}

TrayDrawerPanel::~TrayDrawerPanel() = default;

std::string_view TrayDrawerPanel::widgetName() const noexcept {
  return pendingOpenContext().empty() ? tray::kCanonicalTrayWidgetName : pendingOpenContext();
}

bool TrayDrawerPanel::isContextActive(std::string_view context) const { return context == widgetName(); }

void TrayDrawerPanel::prepareForBar(const BarConfig* bar, wl_output* output) {
  if (!m_config) {
    return;
  }
  const auto& config = m_config->config();
  if (!bar && !config.bars.empty()) {
    bar = &config.bars.front();
  }
  m_source = {.barName = bar ? bar->name : std::string{}, .output = output};
  const auto name = std::string(widgetName());
  m_resolved =
      bar ? tray::resolvedTrayOptions(config, *bar, name) : tray::resolvedTrayOptions(config, BarConfig{}, name);
}

PanelPlacement TrayDrawerPanel::panelPlacement() const noexcept {
  return m_resolved.options.detachedPanel ? PanelPlacement::Floating : PanelPlacement::Attached;
}

std::optional<float> TrayDrawerPanel::detachedBackgroundOpacityOverride() const noexcept {
  return m_resolved.options.detachedPanel ? m_resolved.drawerBackgroundOpacity : std::nullopt;
}

float TrayDrawerPanel::resolvedItemGap() const {
  const auto& background = m_resolved.background;
  const float padding =
      m_resolved.options.matchAdjacentSpacing && background.enabled ? background.padding * contentScale() : 0.0F;
  return m_resolved.options.inlineEntryGap + 2.0F * padding;
}

float TrayDrawerPanel::preferredWidth() const {
  const float itemSize = scaled(m_resolved.drawerItemSize.value_or(Style::baseGlyphSize));
  const float gap = resolvedItemGap();
  const std::size_t drawerColumns = m_resolved.options.panelGridColumns;
  const std::size_t cols = std::min<std::size_t>(drawerColumns, std::max<std::size_t>(1, visibleItemCount()));
  const float contentWidth = static_cast<float>(cols) * itemSize + static_cast<float>(cols > 1 ? cols - 1 : 0) * gap;
  const float panelPadding = scaled(Style::panelPadding) * 2.0F;
  return contentWidth + panelPadding;
}

float TrayDrawerPanel::preferredHeight() const {
  const float itemSize = scaled(m_resolved.drawerItemSize.value_or(Style::baseGlyphSize));
  const float gap = resolvedItemGap();
  const std::size_t count = std::max<std::size_t>(1, visibleItemCount());
  const std::size_t drawerColumns = m_resolved.options.panelGridColumns;
  const std::size_t rows = (count + drawerColumns - 1U) / drawerColumns;
  const float contentHeight = static_cast<float>(rows) * itemSize + static_cast<float>(rows > 1 ? rows - 1 : 0) * gap;
  const float panelPadding = scaled(Style::panelPadding) * 2.0F;
  return contentHeight + panelPadding;
}

void TrayDrawerPanel::create() {
  if (m_config == nullptr) {
    return;
  }

  auto options = m_resolved.options;
  options.drawerMode = false;
  options.itemActivated = [] { PanelManager::instance().closePanelById("tray-drawer"); };
  options.panelGridMode = true;
  options.customItemSize = m_resolved.drawerItemSize;
  m_drawerWidget = std::make_unique<TrayWidget>(*m_config, m_tray, std::move(options));
  m_drawerWidget->setContentScale(contentScale());
  m_drawerWidget->setConfigName(std::string(widgetName()));
  m_drawerWidget->setActionContext(std::move(m_source));
  m_drawerWidget->setBarBackgroundSpec(m_resolved.background);
  m_drawerWidget->setAnimationManager(m_animations);
  // Replacing the icon grid is structural. An update-only frame ignores the layout
  // invalidation raised by those new nodes, so they stay stacked at the origin.
  m_drawerWidget->setUpdateCallback([] {
    PanelManager::instance().requestUpdateOnly();
    PanelManager::instance().requestLayout();
  });
  m_drawerWidget->setRedrawCallback([] { PanelManager::instance().requestRedraw(); });
  m_drawerWidget->setFrameTickRequestCallback([] { PanelManager::instance().requestFrameTick(); });
  m_drawerWidget->setPanelToggleCallback([](std::string_view id, std::string_view context, std::optional<float> ax,
                                            std::optional<float> ay, Widget::PanelActivation activation) {
    PanelOpenRequest request{
        .anchorX = ax.has_value() ? std::round(*ax) : 0.0F,
        .anchorY = ay.has_value() ? std::round(*ay) : 0.0F,
        .hasAnchorPosition = ax.has_value() && ay.has_value(),
        .context = context,
    };
    if (activation == Widget::PanelActivation::Open) {
      PanelManager::instance().openPanel(std::string(id), request);
    } else {
      PanelManager::instance().togglePanel(std::string(id), request);
    }
  });
  m_drawerWidget->create();
  setRoot(m_drawerWidget->releaseRoot());
}

void TrayDrawerPanel::onClose() {
  m_drawerWidget.reset();
  clearReleasedRoot();
}

void TrayDrawerPanel::setAnimationManager(AnimationManager* mgr) noexcept {
  Panel::setAnimationManager(mgr);
  if (m_drawerWidget != nullptr) {
    m_drawerWidget->setAnimationManager(mgr);
  }
}

void TrayDrawerPanel::doLayout(Renderer& renderer, float width, float height) {
  if (m_drawerWidget == nullptr || m_drawerWidget->root() == nullptr) {
    return;
  }
  m_drawerWidget->layout(renderer, width, height);
}

void TrayDrawerPanel::doUpdate(Renderer& renderer) {
  if (m_drawerWidget == nullptr || m_drawerWidget->root() == nullptr) {
    return;
  }
  m_drawerWidget->update(renderer);
}

std::size_t TrayDrawerPanel::visibleItemCount() const {
  if (m_tray == nullptr) {
    return 0;
  }
  const auto& options = m_resolved.options;
  std::size_t visible = 0;
  for (const auto& item : m_tray->items()) {
    if (options.hidePassive && tray::isPassiveStatus(item)) {
      continue;
    }
    const bool hidden = std::ranges::any_of(options.hiddenItems, [&](const std::string& token) {
      return tray::hiddenTokenMatchesItem(token, item);
    });
    const bool pinned = std::ranges::any_of(options.pinnedItems, [&](const std::string& token) {
      return tray::pinnedTokenMatchesItem(token, item);
    });
    if (!hidden && !pinned) {
      ++visible;
    }
  }
  return visible;
}
