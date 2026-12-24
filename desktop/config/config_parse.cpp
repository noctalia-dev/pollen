#include "config/config_parse.h"

#include "config/config_merge.h"
#include "config/schema/config_schema.h"
#include "config/schema/config_sections.h"
#include "config/schema/engine.h"
#include "config/widget_config.h"
#include "core/log.h"
#include "launcher/launcher_provider.h"
#include "scripting/plugin_id.h"
#include "shell/desktop/desktop_widget_settings_registry.h"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

namespace pollen::desktop::config {

  namespace {

    constexpr Logger kLog("config");

    template <typename T>
    void readConfigSection(
        const toml::table& table, T& target, const pollen::desktop::config::schema::Schema<T>& sectionSchema,
        std::string_view path, pollen::desktop::config::schema::Diagnostics& diagnostics
    ) {
      T candidate = target;
      try {
        pollen::desktop::config::schema::readInto(table, candidate, sectionSchema, path, diagnostics);
        target = std::move(candidate);
      } catch (const std::exception& e) {
        diagnostics.error(std::string(path), e.what());
        kLog.warn("{}: {}", path, e.what());
      }
    }

    std::optional<double> finiteDouble(const toml::node_view<const toml::node>& node) {
      if (auto v = node.value<double>()) {
        if (!std::isfinite(*v)) {
          return std::nullopt;
        }
        return v;
      }
      if (auto v = node.value<int64_t>()) {
        return static_cast<double>(*v);
      }
      return std::nullopt;
    }

    std::vector<std::string> readStringArray(const toml::node& node) {
      std::vector<std::string> result;
      if (const auto* arr = node.as_array()) {
        for (const auto& item : *arr) {
          if (const auto* str = item.as_string()) {
            result.push_back(str->get());
          }
        }
      }
      return result;
    }

    // Returns true if `key` is a color-typed setting for `widget`, per the widget
    // setting schema (the single source, not a hand-maintained key list).
    const schema::WidgetSettingField* findColorField(const schema::WidgetSettingSchema& fields, std::string_view key) {
      const auto it = std::ranges::find(fields, key, &schema::WidgetSettingField::key);
      if (it == fields.end() || it->type != schema::WidgetSettingType::Color) {
        return nullptr;
      }
      return &*it;
    }

    void validateWidgetColorSettingValue(const WidgetSettingValue& value, const std::string& context) {
      const auto* raw = std::get_if<std::string>(&value);
      if (raw == nullptr) {
        throw std::runtime_error(context + ": expected string ColorSpec");
      }
      if (StringUtils::trim(*raw).empty()) {
        throw std::runtime_error(context + ": empty color value is not valid here");
      }
      colorSpecFromConfigString(*raw, context);
    }

    void validateWidgetColorSettings(std::string_view widgetName, const WidgetConfig& widget) {
      const auto fields = settings::widgetSettingSchema(widget.type);
      for (const auto& [key, value] : widget.settings) {
        if (findColorField(fields, key) == nullptr) {
          continue;
        }
        validateWidgetColorSettingValue(value, "widget." + std::string(widgetName) + "." + key);
      }
    }

    void validateWidgetScaleSetting(std::string_view widgetName, const WidgetConfig& widget) {
      if (!widget.hasSetting("scale")) {
        return;
      }
      resolveWidgetContentScale(1.0F, &widget, "widget." + std::string(widgetName) + ".scale");
    }

    void validateWidgetSettings(std::string_view widgetName, const WidgetConfig& widget, const toml::table& entry) {
      if (const auto* background = entry.get("background"); background && !background->is_boolean()) {
        throw std::runtime_error("background: expected a boolean");
      }
      validateWidgetColorSettings(widgetName, widget);
      validateWidgetScaleSetting(widgetName, widget);
      if (auto error = settings::validateWidgetSemantics(widget.type, &widget); error.has_value()) {
        throw std::runtime_error("widget." + std::string(widgetName) + ": " + *error);
      }
    }

    void validateDesktopWidgetColorSettings(const DesktopWidgetState& widget, std::string_view section) {
      const auto fields = desktop_settings::desktopWidgetSettingSchema(widget.type);
      for (const auto& [key, value] : widget.settings) {
        if (findColorField(fields, key) == nullptr) {
          continue;
        }
        validateWidgetColorSettingValue(value, std::string(section) + ".widget." + widget.id + ".settings." + key);
      }
    }

    DesktopWidgetState
    readDesktopWidgetState(std::string_view id, const toml::table& widgetTable, std::string_view colorSection) {
      DesktopWidgetState widget;
      widget.id = std::string(id);
      if (auto explicitId = widgetTable["id"].value<std::string>()) {
        widget.id = *explicitId;
      }
      if (auto type = widgetTable["type"].value<std::string>()) {
        widget.type = *type;
      }
      if (auto output = widgetTable["output"].value<std::string>()) {
        widget.outputName = *output;
      }
      if (auto cx = finiteDouble(widgetTable["cx"])) {
        widget.cx = static_cast<float>(*cx);
      }
      if (auto cy = finiteDouble(widgetTable["cy"])) {
        widget.cy = static_cast<float>(*cy);
      }
      if (auto placementWidth = finiteDouble(widgetTable["placement_width"])) {
        widget.placementWidth = std::max(0.0F, static_cast<float>(*placementWidth));
      }
      if (auto placementHeight = finiteDouble(widgetTable["placement_height"])) {
        widget.placementHeight = std::max(0.0F, static_cast<float>(*placementHeight));
      }
      if (auto boxWidth = finiteDouble(widgetTable["box_width"])) {
        widget.boxWidth = std::max(0.0F, static_cast<float>(*boxWidth));
      }
      if (auto boxHeight = finiteDouble(widgetTable["box_height"])) {
        widget.boxHeight = std::max(0.0F, static_cast<float>(*boxHeight));
      }
      if (auto rotation = finiteDouble(widgetTable["rotation"])) {
        widget.rotationRad = static_cast<float>(*rotation);
      }
      if (auto flipX = widgetTable["flip_x"].value<bool>()) {
        widget.flipX = *flipX;
      }
      if (auto flipY = widgetTable["flip_y"].value<bool>()) {
        widget.flipY = *flipY;
      }
      if (auto enabled = widgetTable["enabled"].value<bool>()) {
        widget.enabled = *enabled;
      }
      if (const auto* settingsTable = widgetTable["settings"].as_table()) {
        forEachWidgetSetting(*settingsTable, [&widget](std::string key, const toml::node& value) {
          if (auto parsed = readWidgetSettingValue(value); parsed.has_value()) {
            widget.settings.emplace(std::move(key), std::move(*parsed));
          }
        });
      }
      validateDesktopWidgetColorSettings(widget, colorSection);
      return widget;
    }

    void parseWidgetsPlacementSection(
        const toml::table& sectionTbl, DesktopWidgetsGridState& grid, std::vector<DesktopWidgetState>& widgets,
        std::string_view colorSection
    ) {
      if (const auto* gridTable = sectionTbl["grid"].as_table()) {
        if (auto visible = (*gridTable)["visible"].value<bool>()) {
          grid.visible = *visible;
        }
        if (auto cellSize = (*gridTable)["cell_size"].value<int64_t>()) {
          grid.cellSize = std::clamp(static_cast<std::int32_t>(*cellSize), 8, 256);
        }
        if (auto majorInterval = (*gridTable)["major_interval"].value<int64_t>()) {
          grid.majorInterval = std::clamp(static_cast<std::int32_t>(*majorInterval), 1, 16);
        }
      }
      if (const auto* widgetsTable = sectionTbl["widget"].as_table()) {
        std::vector<DesktopWidgetState> parsedWidgets;
        parsedWidgets.reserve(widgetsTable->size());
        for (const auto& [idNode, widgetNode] : *widgetsTable) {
          const auto* widgetTable = widgetNode.as_table();
          if (widgetTable == nullptr) {
            continue;
          }
          DesktopWidgetState widget;
          try {
            widget = readDesktopWidgetState(idNode.str(), *widgetTable, colorSection);
          } catch (const std::exception& e) {
            kLog.warn("{}.widget.{}: {}", colorSection, idNode.str(), e.what());
            continue;
          }
          if (!widget.id.empty() && !widget.type.empty()) {
            parsedWidgets.push_back(std::move(widget));
          }
        }

        std::vector<std::string> order;
        bool orderSpecified = false;
        if (const auto* orderNode = sectionTbl.get("widget_order")) {
          order = readStringArray(*orderNode);
          orderSpecified = true;
        }

        widgets.clear();
        std::vector<bool> used(parsedWidgets.size(), false);
        for (const auto& orderedId : order) {
          for (std::size_t i = 0; i < parsedWidgets.size(); ++i) {
            if (!used[i] && parsedWidgets[i].id == orderedId) {
              used[i] = true;
              widgets.push_back(std::move(parsedWidgets[i]));
              break;
            }
          }
        }
        if (!orderSpecified) {
          for (std::size_t i = 0; i < parsedWidgets.size(); ++i) {
            if (!used[i]) {
              widgets.push_back(std::move(parsedWidgets[i]));
            }
          }
        }
      }
    }

  } // namespace

  void parseConfigTable(const toml::table& tbl, Config& config, bool logSummary, bool logSchemaDiagnostics) {
    // Diagnostics raised by schema-driven sections (e.g. unknown enum values).
    // Flushed to the log below, preserving the legacy warn-and-continue behavior.
    schema::Diagnostics schemaDiag;

    // Monitor fields are validated against the shared instance, including its type.
    if (const auto* widgetTbl = tbl["widget"].as_table()) {
      for (const auto& [name, node] : *widgetTbl) {
        const auto* entryTbl = node.as_table();
        if (entryTbl == nullptr) {
          continue;
        }

        const std::string widgetName(name.str());
        WidgetConfig wc = readBarWidgetConfig(widgetName, *entryTbl, config);
        try {
          validateWidgetSettings(widgetName, wc, *entryTbl);
          config.widgets[widgetName] = std::move(wc);
        } catch (const std::exception& e) {
          config.widgets.erase(widgetName);
          kLog.warn("widget.{}: {}", widgetName, e.what());
        }
      }
    }

    // Parse [bar.*] named subtables
    {
      const auto* barTblMap = tbl["bar"].as_table();
      if (!barTblMap) {
        barTblMap = &defaultBars();
      }
      std::vector<BarConfig> parsedBars;
      for (const auto& [barName, barNode] : *barTblMap) {
        const auto* barTbl = barNode.as_table();
        if (barTbl == nullptr) {
          continue;
        }

        BarConfig bar;
        bar.name = std::string(barName.str());
        // position is read explicitly (the base bar always emits it; monitor
        // overrides emit it conditionally), the rest via the shared schema.
        if (auto v = (*barTbl)["position"].value<std::string>()) {
          bar.position = *v;
        }
        readConfigSection(*barTbl, bar, schema::barFieldsSchema(), "bar." + bar.name, schemaDiag);

        // Parse [bar.<name>.monitor.*] overrides; toml++ preserves insertion order.
        if (const auto* monTblMap = (*barTbl)["monitor"].as_table()) {
          for (const auto& [monName, monNode] : *monTblMap) {
            const auto* monTbl = monNode.as_table();
            if (monTbl == nullptr) {
              continue;
            }
            BarMonitorOverride ovr;
            ovr.name = std::string(monName.str());
            ovr.match = ovr.name;
            readConfigSection(
                *monTbl, ovr, schema::barMonitorOverrideSchema(),
                "bar." + bar.name + ".monitor." + std::string(monName.str()), schemaDiag
            );
            if (const auto* widgets = (*monTbl)[ipc::kMonitorWidget].as_table()) {
              for (const auto& [key, widget] : *widgets) {
                const auto* entry = widget.as_table();
                if (!entry) {
                  continue;
                }
                const std::string name(key.str());
                auto fields = readWidgetFields(*entry);
                try {
                  validateWidgetSettings(name, resolveBarWidget(config, name, &fields), *entry);
                  ovr.widgets.emplace(name, std::move(fields));
                } catch (const std::exception& e) {
                  kLog.warn("bar.{}.monitor.{}.widget.{}: {}", bar.name, ovr.name, name, e.what());
                }
              }
            }
            bar.monitorOverrides.push_back(std::move(ovr));
          }
        }

        parsedBars.push_back(std::move(bar));
      }

      std::vector<std::string> order;
      if (const auto* orderNode = (*barTblMap)["order"].as_array()) {
        order = readStringArray(*orderNode);
      }

      std::vector<bool> used(parsedBars.size(), false);
      for (const auto& orderedName : order) {
        for (std::size_t i = 0; i < parsedBars.size(); ++i) {
          if (!used[i] && parsedBars[i].name == orderedName) {
            used[i] = true;
            config.bars.push_back(std::move(parsedBars[i]));
            break;
          }
        }
      }

      for (std::size_t i = 0; i < parsedBars.size(); ++i) {
        if (!used[i]) {
          config.bars.push_back(std::move(parsedBars[i]));
        }
      }
    }

    // Every schema-backed section is read through the section registry, so the loader
    // cannot recognize a section that the validator and exporter do not.
    for (const schema::SectionSpec& spec : schema::sections()) {
      const auto* sectionTbl = tbl[spec.name].as_table();
      if (sectionTbl == nullptr) {
        continue;
      }
      try {
        spec.read(*sectionTbl, config, schemaDiag);
      } catch (const std::exception& e) {
        schemaDiag.error(std::string(spec.name), e.what());
        kLog.warn("{}: {}", spec.name, e.what());
      }
    }

    // Template config files (e.g. user-templates.toml) store palette extensions under
    // [config.custom_colors]; lift them into the canonical theme.templates slot.
    schema::liftTemplateConfigCustomColors(tbl, config, schemaDiag);

    // Default seeding must apply even when the section is absent, so it runs after the
    // registry pass. A schema read can't tell an explicitly empty list from a missing
    // one, so these probe the raw table for the list key.
    const auto hasExplicitArray = [&tbl](std::string_view section, std::string_view key) {
      const auto* sectionTbl = tbl[section].as_table();
      return sectionTbl != nullptr && (*sectionTbl)[key].as_array() != nullptr;
    };
    const bool sessionActionsConfigured = [&tbl] {
      const auto* shellTbl = tbl["shell"].as_table();
      const auto* sessionTbl = shellTbl != nullptr ? (*shellTbl)["session"].as_table() : nullptr;
      return sessionTbl != nullptr && (*sessionTbl)["actions"].as_array() != nullptr;
    }();
    if (!sessionActionsConfigured && config.shell.session.actions.empty()) {
      config.shell.session.actions = defaultSessionPanelActions();
    }
    if (!hasExplicitArray("plugins", "source") && config.plugins.sources.empty()) {
      config.plugins.sources = defaultPluginSources();
    }
    for (auto& builtin : defaultIdleBehaviors()) {
      if (!std::ranges::contains(config.idle.behaviors, builtin.name, &IdleBehaviorConfig::name)) {
        config.idle.behaviors.push_back(std::move(builtin));
      }
    }

    // Launcher providers are resolved after the registry pass, once config.shell is
    // populated. An empty common prefix falls back to '/', and providers that name
    // nothing real (or a disabled plugin, or the fixed Applications provider) are
    // dropped loudly rather than silently ignored.
    if (config.shell.launcher.providerPrefix.empty()) {
      schemaDiag.warn("shell.launcher.provider_prefix", "is empty, falling back to '/'");
      config.shell.launcher.providerPrefix = "/";
    }
    std::unordered_set<std::string> enabledPlugins;
    if (const auto* pluginsTbl = tbl["plugins"].as_table()) {
      if (const auto* enabledArr = (*pluginsTbl)["enabled"].as_array()) {
        for (const auto& node : *enabledArr) {
          if (const auto* strVal = node.as_string()) {
            enabledPlugins.insert(StringUtils::toLower(strVal->get()));
          }
        }
      }
    }
    std::erase_if(config.shell.launcher.providers, [&](const LauncherProviderConfig& provider) {
      if (provider.name == "applications") {
        schemaDiag.warn(
            "shell.launcher.providers.applications", "custom settings are not allowed (Applications is always global)"
        );
        return true;
      }
      const auto isBuiltin = std::ranges::contains(launcher::kBuiltinProviders, provider.name);
      if (!isBuiltin) {
        const std::size_t colon = provider.name.find(':');
        bool isPlugin = false;
        std::string pluginIdStr;
        if (colon != std::string::npos) {
          std::string_view pluginId = std::string_view(provider.name).substr(0, colon);
          std::string_view entryName = std::string_view(provider.name).substr(colon + 1);
          if (scripting::isValidPluginId(pluginId) && scripting::isValidPluginIdSegment(entryName)) {
            isPlugin = true;
            pluginIdStr = std::string(pluginId);
          }
        }
        if (!isPlugin) {
          schemaDiag.warn("shell.launcher.providers." + provider.name, "provider is nonexistent");
          return true;
        }
        if (!enabledPlugins.contains(pluginIdStr)) {
          schemaDiag.warn("shell.launcher.providers." + provider.name, "plugin '" + pluginIdStr + "' is not enabled");
          return true;
        }
      }
      return false;
    });

    // Parse [desktop_widgets]
    if (const auto* desktopWidgetsTbl = tbl["desktop_widgets"].as_table()) {
      auto& desktopWidgets = config.desktopWidgets;
      if (auto v = (*desktopWidgetsTbl)["enabled"].value<bool>()) {
        desktopWidgets.enabled = *v;
      }
      parseWidgetsPlacementSection(*desktopWidgetsTbl, desktopWidgets.grid, desktopWidgets.widgets, "desktop_widgets");
    }

    // Parse [plugin_settings."author/plugin"]: open-ended per-plugin setting maps,
    // validated against the manifest schema (not the static pluginsSchema). Keys may
    // contain '/', so this is a top-level table rather than nested under [plugins].
    if (const auto* pluginSettingsTbl = tbl["plugin_settings"].as_table()) {
      for (const auto& [pluginId, pluginNode] : *pluginSettingsTbl) {
        const auto* perPlugin = pluginNode.as_table();
        if (perPlugin == nullptr) {
          continue;
        }
        auto& bucket = config.plugins.pluginSettings[std::string(pluginId.str())];
        for (const auto& [key, value] : *perPlugin) {
          if (auto parsed = pollen::desktop::config::readWidgetSettingValue(value); parsed.has_value()) {
            bucket[std::string(key.str())] = std::move(*parsed);
          }
        }
      }
    }

    if (logSummary) {
      std::string barOrder;
      for (const auto& bar : config.bars) {
        if (!barOrder.empty()) {
          barOrder += ", ";
        }
        barOrder += bar.name;
      }
      kLog.info("{} bar(s) defined", config.bars.size());
      kLog.info("bar order: {}", barOrder);
      kLog.info("idle behaviors={}", config.idle.behaviors.size());
      std::size_t hookKindsUsed = 0;
      for (const auto& cmds : config.hooks.commands) {
        if (!cmds.empty()) {
          ++hookKindsUsed;
        }
      }
      kLog.info("hooks kinds with commands={}", hookKindsUsed);
    }

    if (logSchemaDiagnostics) {
      for (const auto& entry : schemaDiag.entries) {
        kLog.warn("{}: {}", entry.path, entry.message);
      }
    }
  }

} // namespace pollen::desktop::config
