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

#include <format>

namespace control_center {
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

  void HomeControls::build(
      Flex* left, Flex* right, const ControlCenterConfig& config, const ControlCenterServices& services,
      const TabTitle& title, float scale, const std::function<std::unique_ptr<Node>(HomeCard)>& makeCard
  ) {
    auto previous = std::move(m_plugins);
    m_plugins.clear();
    const auto populate = [&](Flex* column, const std::vector<std::string>& ids) {
      Flex* pending = nullptr;
      for (const auto& id : ids) {
        if (const auto card = ControlRegistry::card(id)) {
          pending = nullptr;
          if (auto node = makeCard(*card)) {
            column->addChild(std::move(node));
          }
          continue;
        }
        ControlTile* control = nullptr;
        if (auto native = ControlRegistry::createTile(id, services)) {
          control = m_native.emplace_back(std::move(native)).get();
        } else if (services.scriptApi && scripting::isValidPluginEntryId(id)) {
          auto& registry = scripting::PluginRegistry::instance();
          registry.ensureScanned();
          const auto entry = registry.resolve(id);
          if (!entry || entry->entry->kind != scripting::PluginEntryKind::Control) {
            continue;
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
          if (presentation == scripting::ControlPresentation::Card) {
            pending = nullptr;
            column->addChild(plugin->createCard());
            continue;
          }
          control = plugin.get();
        } else {
          continue;
        }
        // The first cell fills the row until a second adjacent tile shares it.
        auto* row = pending;
        if (!row) {
          column->addChild(
              ui::row(
                  {.out = &row,
                   .align = FlexAlign::Center,
                   .gap = Style::spaceSm * scale,
                   .height = Style::controlHeightLg * scale}
              )
          );
        }
        auto& tile = m_tiles.emplace_back(*control);
        row->addChild(
            ui::column(
                {.align = FlexAlign::Stretch, .flexGrow = 1.0F},
                tile.create(scale, config.showTileLabels, title(control->detailTab()))
            )
        );
        pending = pending ? nullptr : row;
      }
    };
    populate(left, config.homeLeft);
    populate(right, config.homeRight);
  }

  void HomeControls::sync(float opacity) {
    for (auto& tile : m_tiles) {
      tile.sync(opacity);
    }
  }

  void HomeControls::reconcileCards(Renderer& renderer, float scale) {
    for (auto& [id, plugin] : m_plugins) {
      plugin->reconcileCard(renderer, scale);
    }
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
    m_tiles.clear();
    m_native.clear();
    for (auto& [id, plugin] : m_plugins) {
      plugin->onClose();
    }
  }
} // namespace control_center
