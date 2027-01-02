#include "shell/control_center/home_controls.h"

#include "config/config_service.h"
#include "i18n/i18n.h"
#include "scripting/plugin_id.h"
#include "scripting/plugin_registry.h"
#include "scripting/plugin_runtime_context.h"
#include "shell/control_center/control_center_services.h"
#include "shell/control_center/plugin_control.h"
#include "shell/control_center/tab.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"

#include <algorithm>
#include <format>

namespace control_center {
  namespace {
    constexpr float kColumnInset = Style::panelPadding * 0.5F;

    std::unique_ptr<Flex> placeholder(const HomePreview& preview, const std::string& id, float scale) {
      const auto entry = std::ranges::find(preview.catalog, id, &ControlRegistry::CatalogEntry::id);
      const bool known = entry != preview.catalog.end();
      const bool spacer = id == pollen::desktop::ipc::control_center::kSpacer;
      const auto color = colorSpecFromRole(ColorRole::OnSurfaceVariant);
      return ui::row(
          {.align = FlexAlign::Center,
           .justify = FlexJustify::Center,
           .gap = Style::spaceSm * scale,
           .paddingH = Style::spaceSm * scale,
           .styleRadius = Style::radiusMd,
           .styleRadiusScale = scale,
           .border = colorSpecFromRole(ColorRole::OutlineVariant),
           .minHeight = (spacer ? Style::controlHeightSm : Style::controlHeight) * scale,
           .flexGrow = spacer ? 1.F : 0.F},
          ui::glyph(
              {.glyph = known ? entry->icon : "puzzle", .glyphSize = Style::baseGlyphSize * scale, .color = color}
          ),
          ui::label(
              {.text = known ? entry->label : id,
               .font = {.size = Style::fontSizeCaption * scale},
               .color = color,
               .maxLines = 1,
               .ellipsize = TextEllipsize::End}
          )
      );
    }
  } // namespace

  Node* HomePreview::Item::visible() const { return control && control->visible() ? control : placeholder; }

  HomeControls::HomeControls() = default;
  HomeControls::~HomeControls() = default;

  std::unique_ptr<Flex> HomeControls::Tile::create(float scale, bool labels, std::string_view titleKey) {
    std::function<void()> open;
    if (!titleKey.empty()) {
      open = [tab = control.detailTab()] { PanelManager::instance().showPanel("control-center", {.context = tab}); };
    }
    auto alternate = control.rightClickAction();
    auto activeAction = control.activeAction();
    activeOnly = activeAction.has_value();
    auto tile = ui::splitButton({
        .out = &button,
        .glyph = control.displayIcon(),
        .scale = scale,
        .showLabels = labels,
        .detailTooltip = activeAction ? i18n::tr(activeAction->tooltipKey)
            : open                    ? i18n::tr(titleKey)
                                      : std::string{},
        .onClick =
            [item = &control] {
              item->onClick();
              PanelManager::instance().refresh();
            },
        .onRightClick = alternate ? std::move(alternate) : open,
        .onDetails = activeAction ? std::move(activeAction->run) : std::move(open),
    });
    if (activeAction) {
      button->details()->setGlyph(activeAction->glyph);
    }
    button->action().inputArea()->setOnAxisHandler([item = &control](const auto& data) {
      const auto steps = data.scrollSteps();
      return steps != 0 && item->onScroll(steps > 0 ? -1 : 1);
    });
    return tile;
  }

  void HomeControls::Tile::sync(float opacity) {
    control.sync();
    const bool enabled = control.enabled();
    if (activeOnly) {
      button->setDetailsVisible(control.active());
    }
    button->setState(enabled, control.isToggle() && control.active(), opacity);
    button->action().setGlyph(control.displayIcon());
    const auto name = control.defaultLabel();
    const auto state = enabled ? control.status() : i18n::tr(control.disabledStatusKey());
    button->action().setTooltip(state.empty() ? name : std::format("{} · {}", name, state));
    button->setLabels(name, state);
  }

  std::unique_ptr<Flex> HomeControls::build(
      const ControlCenterServices& services, const TabTitle& title, float scale,
      const std::function<std::unique_ptr<Node>(HomeCard)>& makeCard, HomePreview* preview
  ) {
    m_preview = preview;
    static const ControlCenterConfig defaults;
    const auto& config = preview ? preview->draft
        : services.config        ? services.config->config().controlCenter
                                 : defaults;
    auto root = ui::row(
        {.out = &m_root,
         .align = FlexAlign::Stretch,
         .gap = (Style::panelPadding + kViewInset) * scale,
         .paddingV = kColumnInset * scale}
    );
    auto previous = std::move(m_plugins);
    m_plugins.clear();
    const auto resolvePlugin = [&](const std::string& id) -> PluginControl* {
      if (!services.scriptApi || !scripting::isValidPluginEntryId(id)) {
        return nullptr;
      }
      auto& registry = scripting::PluginRegistry::instance();
      registry.ensureScanned();
      const auto entry = registry.resolve(id);
      if (!entry || entry->entry->kind != scripting::PluginEntryKind::Control) {
        return nullptr;
      }
      auto settings = scripting::seedEntrySettings(*entry->entry, {});
      static const std::unordered_map<std::string, WidgetSettingValue> empty;
      const auto* overrides = &empty;
      if (services.config) {
        const auto& plugins = services.config->config().plugins.pluginSettings;
        if (const auto it = plugins.find(entry->manifest->id); it != plugins.end()) {
          overrides = &it->second;
        }
      }
      scripting::mergePluginSettings(*entry->manifest, *overrides, settings);
      scripting::PluginRuntimeContext context{
          .entryId = id,
          .sourcePath = entry->sourcePath,
          .pluginDir = entry->pluginDir,
          .settings = std::move(settings),
          .scriptApi = *services.scriptApi,
          .fileWatcher = services.fileWatcher,
          .httpClient = services.httpClient,
          .clipboard = services.clipboard,
          .platform = services.platform,
      };
      const auto presentation = entry->entry->controlPresentation;
      const auto old = previous.find(id);
      auto& plugin = m_plugins[id];
      plugin = old != previous.end() && old->second->matches(context, presentation)
          ? std::move(old->second)
          : std::make_unique<PluginControl>(std::move(context), presentation);
      return plugin.get();
    };
    const auto populate = [&](std::size_t lane, const std::vector<std::string>& ids) {
      if (!preview && ids.empty()) {
        return;
      }
      if (lane && m_columns[0]) {
        m_divider = root->addChild(ui::separator({}));
      }
      root->addChild(
          ui::scrollView(
              {.out = &m_columns[lane],
               .contentScale = scale,
               // Tiles have fractional widths. Keep their snapped edges inside the clip.
               .viewportPaddingH = Style::borderWidth * scale,
               .viewportPaddingV = 0,
               .flexGrow = 1.F}
          )
      );
      auto* scroll = m_columns[lane];
      auto* column = scroll->content();
      column->setAlign(FlexAlign::Stretch);
      column->setGap(Style::spaceSm * scale);
      if (preview) {
        preview->columns[lane] = {.scroll = scroll};
        column->setHitTestVisible(false);
        column->setExcludeSubtreeFromTabOrder(true);
        if (ids.empty()) {
          column->addChild(
              ui::column(
                  {.align = FlexAlign::Center, .justify = FlexJustify::Center, .flexGrow = 1.F},
                  ui::label(
                      {.text = i18n::tr("control-center.editor.empty"),
                       .font = {.size = Style::fontSizeBody * scale},
                       .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
                  )
              )
          );
        }
      }
      Flex* pending = nullptr;
      for (const auto& id : ids) {
        const auto addCard = [&](std::unique_ptr<Node> card, bool mayHide = false) {
          pending = nullptr;
          Node* node = card ? column->addChild(std::move(card)) : nullptr;
          if (preview) {
            Node* fallback = !node || mayHide ? column->addChild(placeholder(*preview, id, scale)) : nullptr;
            preview->columns[lane].items.push_back({node, fallback});
          }
        };
        if (const auto card = ControlRegistry::card(id)) {
          addCard(preview && *card == HomeCard::Spacer ? nullptr : makeCard(*card), *card == HomeCard::Battery);
          continue;
        }
        ControlTile* control = nullptr;
        if (auto native = ControlRegistry::createTile(id, services)) {
          control = m_native.emplace_back(std::move(native)).get();
        } else if (auto* plugin = resolvePlugin(id)) {
          if (auto card = plugin->createCard()) {
            addCard(std::move(card), true);
            continue;
          }
          control = plugin;
        } else {
          if (preview) {
            addCard(nullptr);
          }
          continue;
        }
        // The first cell fills the row until a second adjacent tile shares it.
        auto* row = pending;
        if (!row) {
          column->addChild(ui::row({.out = &row, .align = FlexAlign::Stretch, .gap = Style::spaceSm * scale}));
        }
        auto& tile = m_tiles.emplace_back(*control);
        auto button = tile.create(scale, config.showTileLabels, title(control->detailTab()));
        button->setFlexGrow(1.0F);
        auto* node = row->addChild(std::move(button));
        if (preview) {
          preview->columns[lane].items.push_back({node, nullptr});
        }
        pending = pending ? nullptr : row;
      }
    };
    populate(0, config.homeLeft);
    populate(1, config.homeRight);
    if (!preview) {
      root->addChild(
          ui::column(
              {.out = &m_empty,
               .align = FlexAlign::Center,
               .justify = FlexJustify::Center,
               .flexGrow = 1.0F,
               .visible = false},
              ui::button({.text = i18n::tr("control-center.home.customize"), .glyph = "settings", .onClick = [] {
                            PanelManager::instance().openSettingsWindow("control-center");
                          }})
          )
      );
    }
    return root;
  }

  void HomeControls::sync(float opacity) {
    for (auto& tile : m_tiles) {
      tile.sync(opacity);
    }
  }

  void HomeControls::layout(Renderer& renderer, float scale, float width, float height) {
    for (auto& [id, plugin] : m_plugins) {
      plugin->reconcileCard(renderer, scale);
    }
    if (m_preview) {
      for (const auto& column : m_preview->columns) {
        for (const auto& item : column.items) {
          if (item.placeholder) {
            item.placeholder->setVisible(!item.control || !item.control->visible());
          }
        }
      }
    }
    bool empty = !m_preview;
    for (auto* scroll : m_columns) {
      if (scroll) {
        scroll->content()->setMinHeight(std::max(0.F, height - 2 * kColumnInset * scale));
        empty = empty && std::ranges::none_of(scroll->content()->children(), [](const auto& child) {
                  return child->visible() && !dynamic_cast<Spacer*>(child.get());
                });
      }
    }
    if (m_empty) {
      m_empty->setVisible(empty);
      for (Node* node : {static_cast<Node*>(m_columns[0]), static_cast<Node*>(m_columns[1]), m_divider}) {
        if (node) {
          node->setVisible(!empty);
        }
      }
    }
    m_root->setSize(width, height);
    m_root->layout(renderer);
  }

  void HomeControls::setActive(bool active) {
    for (auto& [id, plugin] : m_plugins) {
      if (active) {
        plugin->onPanelOpen();
      } else {
        plugin->onPanelClose();
      }
    }
  }

  void HomeControls::onClose() {
    m_root = nullptr;
    m_columns = {};
    m_empty = nullptr;
    m_divider = nullptr;
    m_preview = nullptr;
    m_tiles.clear();
    m_native.clear();
    for (auto& [id, plugin] : m_plugins) {
      plugin->onClose();
    }
  }
} // namespace control_center
