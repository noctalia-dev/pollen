#include "config/plugin_widget_settings.h"

#include "i18n/i18n.h"
#include "scripting/plugin_i18n.h"
#include "scripting/plugin_panel_shell.h"
#include "scripting/plugin_registry.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace settings {

  namespace {
    namespace schema = pollen::desktop::config::schema;
    using i18n::tr;

    std::vector<WidgetSettingSpec> pluginPanelShellSettingSpecs(const scripting::PluginEntry& entry, bool named);
  } // namespace

  std::vector<WidgetSettingSpec> manifestSettingSpecs(
      const std::vector<scripting::ManifestField>& fields, const scripting::PluginTranslationCatalog* translations
  ) {
    // Host-injected panel shell fields carry no label key. pluginSettingSpecs() replaces them.
    const auto translate = [&](const std::string& key) {
      if (key.empty() || translations == nullptr) {
        return key;
      }
      return translations->translate(key);
    };

    std::vector<WidgetSettingSpec> specs;
    specs.reserve(fields.size());
    for (const auto& field : fields) {
      WidgetSettingSpec spec;
      spec.schema.key = field.key;
      spec.literalLabel = translate(field.labelKey);
      spec.literalDescription = translate(field.descriptionKey);
      spec.secret = field.secret;
      const auto& section = field.section;
      if (section == "essential"
          || section == "content"
          || section == "appearance"
          || section == "behavior"
          || section == "actions") {
        spec.group = section;
      } else if (!section.empty()) {
        spec.group = "plugin:" + section;
        spec.literalGroup = translate(section);
      }
      spec.schema.minValue = field.minValue;
      spec.schema.maxValue = field.maxValue;
      spec.schema.step = field.step;

      switch (field.type) {
      case scripting::ManifestFieldType::Bool:
        spec.control = WidgetControlKind::Bool;
        spec.schema.defaultValue = field.boolDefault;
        break;
      case scripting::ManifestFieldType::Int:
        spec.control = WidgetControlKind::Int;
        spec.schema.defaultValue = static_cast<std::int64_t>(field.numberDefault);
        break;
      case scripting::ManifestFieldType::Double:
        spec.control = WidgetControlKind::Double;
        spec.schema.defaultValue = field.numberDefault;
        break;
      case scripting::ManifestFieldType::StringList:
        spec.control = WidgetControlKind::StringList;
        spec.schema.defaultValue = field.stringListDefault;
        break;
      case scripting::ManifestFieldType::StringMap:
        spec.control = WidgetControlKind::StringMap;
        spec.schema.defaultValue = field.stringMapDefault;
        break;
      case scripting::ManifestFieldType::File:
        spec.control = WidgetControlKind::File;
        spec.schema.defaultValue = field.stringDefault;
        spec.extensions = field.extensions;
        break;
      case scripting::ManifestFieldType::Folder:
        spec.control = WidgetControlKind::Folder;
        spec.schema.defaultValue = field.stringDefault;
        break;
      case scripting::ManifestFieldType::Select:
        spec.control = WidgetControlKind::Select;
        spec.schema.defaultValue = field.stringDefault;
        spec.literalLabels = true;
        for (const auto& opt : field.options) {
          spec.schema.enumValues.push_back(opt.value);
          spec.options.push_back(WidgetSettingSelectOption{.value = opt.value, .labelKey = translate(opt.labelKey)});
        }
        break;
      case scripting::ManifestFieldType::Color:
        spec.control = WidgetControlKind::ColorSpec;
        spec.schema.defaultValue = field.stringDefault;
        break;
      case scripting::ManifestFieldType::Glyph:
        spec.control = WidgetControlKind::Glyph;
        spec.schema.defaultValue = field.stringDefault;
        break;
      case scripting::ManifestFieldType::String:
      default:
        spec.control = WidgetControlKind::String;
        spec.schema.defaultValue = field.stringDefault;
        break;
      }
      spec.schema.type = schemaTypeForControl(spec.control);

      if (field.visibleWhen.has_value()) {
        spec.visibleWhen = WidgetSettingVisibility{field.visibleWhen->key, field.visibleWhen->values};
      }
      specs.push_back(std::move(spec));
    }
    return specs;
  }

  std::vector<WidgetSettingSpec> pluginSettingSpecs(
      const scripting::PluginManifest& manifest, const scripting::PluginTranslationCatalog* translations
  ) {
    auto specs = manifestSettingSpecs(manifest.settings, translations);
    // A panel may repeat a plugin key. Both read the same override.
    const auto add = [&specs](std::vector<WidgetSettingSpec> more) {
      for (auto& spec : more) {
        if (std::ranges::none_of(specs, [&](const auto& seen) { return seen.schema.key == spec.schema.key; })) {
          specs.push_back(std::move(spec));
        }
      }
    };
    const auto isPanel = [](const scripting::PluginEntry& entry) {
      return entry.kind == scripting::PluginEntryKind::Panel;
    };
    const bool named = std::ranges::count_if(manifest.entries, isPanel) > 1;
    for (const auto& entry : manifest.entries) {
      if (!isPanel(entry)) {
        continue;
      }
      auto own = manifestSettingSpecs(entry.settings, translations);
      std::erase_if(own, [&](const auto& spec) {
        return scripting::isPanelShellSettingKey(entry.id, spec.schema.key);
      });
      add(std::move(own));
      add(pluginPanelShellSettingSpecs(entry, named));
    }
    return specs;
  }

  namespace {
    std::vector<WidgetSettingSpec> pluginPanelShellSettingSpecs(const scripting::PluginEntry& entry, bool named) {
      const std::string placementKey = scripting::panelShellSettingKey(entry.id, "placement");
      const std::string positionKey = scripting::panelShellSettingKey(entry.id, "position");
      const std::string openNearClickKey = scripting::panelShellSettingKey(entry.id, "open_near_click");
      const std::string layerKey = scripting::panelShellSettingKey(entry.id, "layer");
      const auto entryPrefix = [&](std::string_view suffix) {
        if (!named) {
          return std::string(suffix);
        }
        std::string label = entry.id;
        label.append(" · ");
        label.append(suffix);
        return label;
      };

      auto placementSpec = [&](const scripting::ManifestField* field) {
        WidgetSettingSpec spec;
        spec.schema.key = placementKey;
        spec.literalLabel = entryPrefix(tr("settings.plugins.panels.placement.label"));
        spec.literalDescription = tr("settings.plugins.panels.placement.description");
        spec.control = WidgetControlKind::Select;
        spec.segmented = true;
        spec.literalLabels = true;
        spec.schema.defaultValue = field != nullptr ? field->defaultValue() : entry.panelPlacementDefault;
        spec.options = {
            {"attached", tr("settings.options.shell.panel-placement.attached")},
            {"floating", tr("settings.options.shell.panel-placement.floating")},
        };
        for (const auto& option : spec.options) {
          spec.schema.enumValues.push_back(option.value);
        }
        spec.schema.type = schemaTypeForControl(spec.control);
        return spec;
      };

      auto positionSpec = [&](const scripting::ManifestField* field) {
        WidgetSettingSpec spec;
        spec.schema.key = positionKey;
        spec.literalLabel = entryPrefix(tr("settings.plugins.panels.position.label"));
        spec.literalDescription = tr("settings.plugins.panels.position.description");
        spec.control = WidgetControlKind::Select;
        spec.literalLabels = true;
        spec.schema.defaultValue = field != nullptr ? field->defaultValue() : entry.panelPositionDefault;
        spec.options = {
            {"auto", tr("settings.options.panel-position.auto")},
            {"center", tr("settings.options.screen-position.center")},
            {"top_left", tr("settings.options.screen-position.top-left")},
            {"top_center", tr("settings.options.screen-position.top-center")},
            {"top_right", tr("settings.options.screen-position.top-right")},
            {"center_left", tr("settings.options.screen-position.center-left")},
            {"center_right", tr("settings.options.screen-position.center-right")},
            {"bottom_left", tr("settings.options.screen-position.bottom-left")},
            {"bottom_center", tr("settings.options.screen-position.bottom-center")},
            {"bottom_right", tr("settings.options.screen-position.bottom-right")},
        };
        for (const auto& option : spec.options) {
          spec.schema.enumValues.push_back(option.value);
        }
        spec.schema.type = schemaTypeForControl(spec.control);
        return spec;
      };

      auto layerSpec = [&](const scripting::ManifestField* field) {
        WidgetSettingSpec spec;
        spec.schema.key = layerKey;
        spec.literalLabel = entryPrefix(tr("settings.plugins.panels.layer.label"));
        spec.literalDescription = tr("settings.plugins.panels.layer.description");
        spec.control = WidgetControlKind::Select;
        spec.segmented = true;
        spec.literalLabels = true;
        spec.schema.defaultValue = field != nullptr ? field->defaultValue() : entry.panelLayerDefault;
        spec.options = {
            {"follow", tr("settings.options.layer.follow")},
            {"top", tr("settings.options.layer.top")},
            {"overlay", tr("settings.options.layer.overlay")},
        };
        for (const auto& option : spec.options) {
          spec.schema.enumValues.push_back(option.value);
        }
        spec.schema.type = schemaTypeForControl(spec.control);
        spec.visibleWhen = WidgetSettingVisibility{placementKey, {"floating"}};
        return spec;
      };

      auto openNearClickSpec = [&](const scripting::ManifestField* field) {
        WidgetSettingSpec spec;
        spec.schema.key = openNearClickKey;
        spec.literalLabel = entryPrefix(tr("settings.plugins.panels.open-near-click.label"));
        spec.literalDescription = tr("settings.plugins.panels.open-near-click.description");
        spec.control = WidgetControlKind::Bool;
        spec.schema.defaultValue = field != nullptr ? field->defaultValue() : entry.panelOpenNearClickDefault;
        spec.schema.type = schema::WidgetSettingType::Bool;
        spec.visibleWhen = WidgetSettingVisibility{
            {placementKey, {"attached"}},
            {positionKey, {"auto"}},
        };
        return spec;
      };

      const scripting::ManifestField* placementField = nullptr;
      const scripting::ManifestField* positionField = nullptr;
      const scripting::ManifestField* openNearClickField = nullptr;
      const scripting::ManifestField* layerField = nullptr;
      for (const auto& field : entry.settings) {
        if (field.key == placementKey) {
          placementField = &field;
        } else if (field.key == positionKey) {
          positionField = &field;
        } else if (field.key == openNearClickKey) {
          openNearClickField = &field;
        } else if (field.key == layerKey) {
          layerField = &field;
        }
      }

      std::vector<WidgetSettingSpec> specs{
          placementSpec(placementField),
          positionSpec(positionField),
          layerSpec(layerField),
          openNearClickSpec(openNearClickField),
      };
      for (auto& spec : specs) {
        spec.group = "panel";
        spec.literalGroup = tr("settings.plugins.panels.title");
      }
      return specs;
    }
  } // namespace

} // namespace settings
