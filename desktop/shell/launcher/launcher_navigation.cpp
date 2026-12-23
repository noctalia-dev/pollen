#include "shell/launcher/launcher_navigation.h"

#include "launcher/launcher_provider.h"
#include "render/core/renderer.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/style.h"

#include <algorithm>
#include <cmath>
#include <utility>

LauncherNavigation::LauncherNavigation(float scale, std::string key, ScrollView* sidebar)
    : RovingListNavHost({
          .axis = sidebar ? RovingListNavAxis::Vertical : RovingListNavAxis::Horizontal,
          .mode = sidebar ? RovingListNavMode::Roving : RovingListNavMode::FollowFocus,
          .scrollIntoView =
              [sidebar](const Node* item) {
                if (sidebar) {
                  sidebar->requestScrollIntoView(item);
                }
              },
          .syncIndexFromSelection = {},
      }),
      m_sidebar(sidebar), m_scale(scale) {
  setTabFocusKey(std::move(key));
}

void LauncherNavigation::reset(bool iconsOnly, bool distribute) {
  clearItems();
  m_buttons.clear();
  m_iconsOnly = iconsOnly;
  m_distribute = distribute;
  m_showLabels = !iconsOnly;
  m_fittedWidth = 0.0F;
  if (m_items != nullptr) {
    removeChild(m_items);
  }
  if (m_sidebar) {
    addChild(
        ui::column(
            {.out = &m_items,
             .align = iconsOnly ? FlexAlign::Center : FlexAlign::Stretch,
             .gap = Style::spaceXs * 0.5F * m_scale}
        )
    );
  } else {
    addChild(
        ui::row({.out = &m_items, .align = FlexAlign::Center, .gap = Style::spaceXs * m_scale, .fillWidth = true})
    );
  }
}

void LauncherNavigation::addOption(const LauncherCategory& item, const std::function<void()>& activate, bool divider) {
  if (divider) {
    m_items->addChild(
        ui::separator(
            {.spacing = Style::spaceXs * m_scale,
             .width = m_iconsOnly ? std::optional{Style::controlHeightSm * m_scale} : std::nullopt}
        )
    );
  }
  auto button = ui::button({
      .text = m_iconsOnly ? "" : item.label,
      .glyph = item.glyphName,
      .font = m_iconsOnly ? std::nullopt : std::optional{TextFont{.size = Style::fontSizeBody * m_scale}},
      .glyphSize = Style::baseGlyphSize * m_scale,
      .controlHeight = Style::controlHeightSm * m_scale,
      .contentAlign = m_sidebar && !m_iconsOnly ? ButtonContentAlign::Start : ButtonContentAlign::Center,
      .variant = ButtonVariant::Tab,
      .tooltip = item.label,
      .paddingH = (m_sidebar          ? Style::spaceMd
                       : m_distribute ? 0.0F
                                      : Style::spaceSm)
          * m_scale,
      .gap = Style::spaceSm * m_scale,
      .styleRadius = Style::radiusMd,
      .styleRadiusScale = m_scale,
      .flexGrow = m_distribute ? 1.0F : 0.0F,
      .onClick = activate,
  });
  registerItem(button.get(), activate);
  m_buttons.push_back({button.get(), item.label});
  m_items->addChild(std::move(button));
}

void LauncherNavigation::select(std::optional<std::size_t> index) {
  for (std::size_t i = 0; i < m_buttons.size(); ++i) {
    Button* button = m_buttons[i].button;
    if (m_sidebar && index == i && !button->selected()) {
      m_sidebar->requestScrollIntoView(button);
    }
    button->setSelected(index == i);
  }
  notifyExternalSelectionChanged();
}

bool LauncherNavigation::fit(Renderer& renderer) {
  if (m_buttons.empty() || !visible()) {
    return false;
  }
  const auto count = static_cast<float>(m_buttons.size());
  if (m_sidebar) {
    const float current = m_buttons.front().button->minHeight();
    const float available = m_sidebar->contentViewportHeight() - m_items->height() + count * current;
    const float height =
        std::clamp(std::floor(available / count), Style::controlHeightSm * m_scale, Style::controlHeight * m_scale);
    if (std::abs(height - current) < 0.5F) {
      return false;
    }
    for (const auto& entry : m_buttons) {
      entry.button->setControlHeight(height);
    }
    return true;
  }
  if (m_iconsOnly || width() == m_fittedWidth) {
    return false;
  }
  m_fittedWidth = width();
  // Collapse the entire strip to glyphs before any labels get truncated.
  float labels = 0.0F;
  for (const auto& entry : m_buttons) {
    const float size = std::ceil(renderer.measureText(entry.label, {.size = Style::fontSizeBody * m_scale}).width);
    labels = m_distribute ? std::max(labels, size * count) : labels + size;
  }
  const float chrome = (count * (Style::baseGlyphSize + 3 * Style::spaceSm) + (count - 1) * Style::spaceXs) * m_scale;
  const bool show = labels + chrome <= width();
  if (show == m_showLabels) {
    return false;
  }
  m_showLabels = show;
  for (const auto& entry : m_buttons) {
    entry.button->setText(show ? entry.label : "");
  }
  return true;
}
