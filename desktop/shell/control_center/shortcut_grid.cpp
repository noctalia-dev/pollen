#include "shell/control_center/shortcut_grid.h"

#include "config/config_service.h"
#include "i18n/i18n.h"
#include "shell/control_center/control_center_services.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"

#include <algorithm>
#include <array>
#include <format>

namespace control_center {
  namespace {
    constexpr std::size_t kColumns = 2;
    constexpr std::size_t kCells = kColumns * 3;
    // Keep the pager in the last cell so changing pages never moves the controls below it.
    constexpr std::size_t kPagedCount = kCells - 1;

    std::size_t pageCount(std::size_t count) { return (count + kPagedCount - 1) / kPagedCount; }

    Button::ButtonPalette shortcutPalette(bool active) {
      auto palette = Button::defaultPalette(ButtonVariant::Default);
      const auto fill = colorSpecFromRole(active ? ColorRole::PrimaryContainer : ColorRole::SurfaceContainerHigh);
      const auto label = colorSpecFromRole(active ? ColorRole::OnPrimaryContainer : ColorRole::OnSurface);
      palette.normal = {fill, clearColorSpec(), label};
      palette.hover = {fill, colorSpecFromRole(ColorRole::Hover), label};
      palette.pressed = {fill, colorSpecFromRole(ColorRole::Primary), label};
      palette.disabled.bg = fill;
      palette.disabled.border = clearColorSpec();
      return palette;
    }
  } // namespace

  std::unique_ptr<Flex> ShortcutGrid::Tile::create(float scale, bool labels, bool compact, std::string_view titleKey) {
    const float height = Style::controlHeightLg * scale;
    const float gap = (compact ? Style::spaceXs : Style::spaceSm) * scale;
    constexpr float radius = Style::radiusLg;
    auto row = ui::row({.out = &root, .align = FlexAlign::Center, .height = height});
    std::function<void()> open;
    if (!titleKey.empty()) {
      open = [tab = shortcut->detailTab()] { PanelManager::instance().showPanel("control-center", {.context = tab}); };
    }
    auto alternate = shortcut->rightClickAction();
    const bool rtl = Style::rtl();
    const float inset = labels ? Style::spaceSm * scale : 0.0F;
    auto main = ui::button(
        {.out = &action,
         .glyph = shortcut->displayIcon(),
         .glyphSize = (compact ? Style::baseGlyphSize : kActionGlyphSize) * scale,
         .controlHeight = height,
         .contentAlign = labels ? ButtonContentAlign::Start : ButtonContentAlign::Center,
         .paddingRight = open && !rtl ? 0.0F : inset,
         .paddingLeft = open && rtl ? 0.0F : inset,
         .gap = gap,
         .styleRadius = radius,
         .styleRadiusScale = scale,
         .height = height,
         .flexGrow = 1.0F,
         .onClick =
             [item = shortcut.get()] {
               item->onClick();
               PanelManager::instance().refresh();
             },
         .onRightClick = alternate ? std::move(alternate) : open}
    );
    main->inputArea()->setOnAxis([item = shortcut.get()](const auto& data) {
      if (const auto steps = data.scrollSteps(); steps != 0) {
        item->onScroll(steps > 0 ? -1 : 1);
      }
    });
    if (labels) {
      main->addChild(
          ui::column(
              {.align = FlexAlign::Stretch, .justify = FlexJustify::Center, .flexGrow = 1.0F},
              ui::label(
                  {.out = &title,
                   .fontSize = Style::fontSizeCaption * scale,
                   .fontWeight = FontWeight::SemiBold,
                   .maxLines = 1}
              ),
              ui::label({.out = &status, .fontSize = Style::fontSizeMini * scale, .maxLines = 1})
          )
      );
    }
    row->addChild(std::move(main));
    if (open) {
      const Radii left{radius, 0, 0, radius};
      const Radii right{0, radius, radius, 0};
      action->setStyleRadii(rtl ? right : left, scale);
      row->addChild(
          ui::button(
              {.out = &details,
               .glyph = rtl ? "chevron-left" : "chevron-right",
               .glyphSize = Style::fontSizeBody * scale,
               .controlHeight = height,
               .tooltip = i18n::tr(titleKey),
               .padding = 0,
               .width = (compact ? Style::controlHeightSm - Style::spaceXs : Style::controlHeightSm) * scale,
               .height = height,
               .onClick = std::move(open)}
          )
      );
      details->setStyleRadii(rtl ? left : right, scale);
    }
    return row;
  }

  void ShortcutGrid::Tile::sync(float opacity) {
    const bool enabled = shortcut->enabled();
    const bool selected = enabled && shortcut->isToggle() && shortcut->active();
    if (active != selected || enabled != action->enabled()) {
      const auto palette = shortcutPalette(selected);
      action->setCustomPalette(palette);
      action->setEnabled(enabled);
      if (details) {
        auto arrow = palette;
        if (!selected) {
          arrow.normal.label = colorSpecFromRole(ColorRole::OnSurfaceVariant);
        }
        details->setCustomPalette(arrow);
      }
      if (title) {
        const auto textColor = enabled ? palette.normal.label : palette.disabled.label;
        title->setColor(textColor);
        status->setColor(enabled && !selected ? colorSpecFromRole(ColorRole::OnSurfaceVariant) : textColor);
      }
      active = selected;
    }
    action->setSurfaceOpacity(selected ? 1.0F : opacity);
    if (details) {
      details->setSurfaceOpacity(selected ? 1.0F : opacity);
    }
    action->setGlyph(shortcut->displayIcon());
    const auto name = shortcut->defaultLabel();
    const auto state = enabled ? shortcut->status() : i18n::tr("control-center.shortcuts.unavailable");
    action->setTooltip(state.empty() ? name : std::format("{} · {}", name, state));
    if (title) {
      title->setText(name);
      status->setText(state);
      status->setVisible(!state.empty());
    }
  }

  void ShortcutGrid::loadShortcuts(const ControlCenterServices& services) {
    const auto* config = services.config ? &services.config->config() : nullptr;
    const auto entries = config ? config->controlCenter.shortcuts : defaultControlCenterShortcuts();
    // Keep plugin runtimes across view changes unless the plugin configuration changed.
    auto previous = std::move(m_tiles);
    m_tiles.clear();
    if (config && m_plugins != config->plugins) {
      previous.clear();
      m_plugins = config->plugins;
    }
    for (const auto& entry : entries) {
      if (config && !ShortcutRegistry::isAvailable(entry.type, *config)) {
        continue;
      }
      const auto reusable = std::ranges::find_if(previous, [&](const Tile& tile) {
        return tile.shortcut && tile.shortcut->id() == entry.type;
      });
      auto shortcut = reusable == previous.end() ? ShortcutRegistry::create(entry.type, services.shortcutServices())
                                                 : std::move(reusable->shortcut);
      if (shortcut) {
        m_tiles.push_back({std::move(shortcut)});
      }
    }
  }

  std::unique_ptr<Flex> ShortcutGrid::pager(float scale) {
    const auto pages = pageCount(m_tiles.size());
    const auto changePage = [this, pages](std::size_t delta) {
      m_page = (m_page + delta) % pages;
      PanelManager::instance().refresh();
    };
    return ui::row(
        {.align = FlexAlign::Center, .justify = FlexJustify::Center, .gap = Style::spaceSm * scale},
        iconButton(scale, "chevron-left", [changePage, pages] { changePage(pages - 1); }),
        ui::label({.out = &m_pageLabel, .fontSize = Style::fontSizeCaption * scale}),
        iconButton(scale, "chevron-right", [changePage] { changePage(1); })
    );
  }

  std::unique_ptr<Flex>
  ShortcutGrid::create(const ControlCenterServices& services, const VisibleTabTitle& tabTitle, float scale) {
    loadShortcuts(services);
    const auto* config = services.config ? &services.config->config().controlCenter : nullptr;
    const bool labels = !config || config->showShortcutLabels;
    const bool compact = config && config->width < ControlCenterConfig::kDefaultWidth;
    const std::size_t count = m_tiles.size() > kCells ? kPagedCount : kCells;
    const float gap = Style::spaceSm * scale;
    auto grid = ui::column({.align = FlexAlign::Stretch, .gap = gap, .visible = !m_tiles.empty()});
    std::array<Flex*, kCells> cells{};
    for (std::size_t start = 0; start < std::min(count, m_tiles.size()); start += kColumns) {
      auto row = ui::row({.align = FlexAlign::Center, .gap = gap, .height = Style::controlHeightLg * scale});
      for (std::size_t slot = start; slot < start + kColumns; ++slot) {
        row->addChild(ui::column({.out = &cells[slot], .align = FlexAlign::Stretch, .flexGrow = 1.0F}));
      }
      grid->addChild(std::move(row));
    }
    for (std::size_t i = 0; i < m_tiles.size(); ++i) {
      auto& tile = m_tiles[i];
      cells[i % count]->addChild(tile.create(scale, labels, compact, tabTitle(tile.shortcut->detailTab())));
    }
    if (m_tiles.size() > kCells) {
      cells.back()->addChild(pager(scale));
    }
    return grid;
  }

  void ShortcutGrid::sync(float opacity) {
    if (m_pageLabel) {
      m_pageLabel->setText(std::format("{}/{}", m_page + 1, pageCount(m_tiles.size())));
    }
    for (std::size_t i = 0; i < m_tiles.size(); ++i) {
      auto& tile = m_tiles[i];
      const bool visible = !m_pageLabel || i / kPagedCount == m_page;
      tile.root->setVisible(visible);
      if (visible) {
        tile.sync(opacity);
      }
    }
  }

  void ShortcutGrid::setActive(bool active) {
    for (auto& tile : m_tiles) {
      if (active) {
        tile.shortcut->onPanelOpen();
      } else {
        tile.shortcut->onPanelClose();
      }
    }
  }

  void ShortcutGrid::onClose() {
    for (auto& tile : m_tiles) {
      tile = Tile{std::move(tile.shortcut)};
    }
    m_pageLabel = nullptr;
    m_page = 0;
  }
} // namespace control_center
