#include "config/widget_settings_registry.h"

#include "config/font_family_catalog.h"
#include "config/font_weight_catalog.h"
#include "config/font_weight_i18n.h"
#include "config/plugin_widget_settings.h"
#include "config/schema/ranges.h"
#include "i18n/i18n.h"
#include "scripting/plugin_i18n.h"
#include "scripting/plugin_panel_shell.h"
#include "scripting/plugin_registry.h"
#include "shell/bar/widget_gesture_defaults.h"
#include "shell/bar/widgets/active_window_widget_definition.h"
#include "shell/bar/widgets/audio_visualizer_widget_definition.h"
#include "shell/bar/widgets/battery_widget_definition.h"
#include "shell/bar/widgets/bluetooth_widget_definition.h"
#include "shell/bar/widgets/brightness_widget_definition.h"
#include "shell/bar/widgets/caffeine_widget_definition.h"
#include "shell/bar/widgets/clipboard_widget_definition.h"
#include "shell/bar/widgets/clock_widget_definition.h"
#include "shell/bar/widgets/color_picker_widget_definition.h"
#include "shell/bar/widgets/control_center_widget_definition.h"
#include "shell/bar/widgets/custom_button_widget_definition.h"
#include "shell/bar/widgets/dock/definition.h"
#include "shell/bar/widgets/keyboard_layout_widget_definition.h"
#include "shell/bar/widgets/launcher_widget_definition.h"
#include "shell/bar/widgets/lock_keys_widget_definition.h"
#include "shell/bar/widgets/media_widget_definition.h"
#include "shell/bar/widgets/network_widget_definition.h"
#include "shell/bar/widgets/nightlight_widget_definition.h"
#include "shell/bar/widgets/notification_widget_definition.h"
#include "shell/bar/widgets/power_profile_widget_definition.h"
#include "shell/bar/widgets/privacy_widget_definition.h"
#include "shell/bar/widgets/screenshot_widget_definition.h"
#include "shell/bar/widgets/session_widget_definition.h"
#include "shell/bar/widgets/settings_widget_definition.h"
#include "shell/bar/widgets/spacer_widget_definition.h"
#include "shell/bar/widgets/sysmon_widget_definition.h"
#include "shell/bar/widgets/text_widget_definition.h"
#include "shell/bar/widgets/theme_mode_widget_definition.h"
#include "shell/bar/widgets/tray_widget_definition.h"
#include "shell/bar/widgets/volume_widget_definition.h"
#include "shell/bar/widgets/wallpaper_widget_definition.h"
#include "shell/bar/widgets/weather_widget_definition.h"
#include "shell/bar/widgets/workspaces_widget_definition.h"
#include "ui/style.h"

#include <algorithm>
#include <array>
#include <format>
#include <iterator>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>

namespace settings {
  namespace schema = pollen::desktop::config::schema;

  // File/Folder/Glyph carry a String value; Select an Enum; ColorSpec a Color; the rest map 1:1.
  schema::WidgetSettingType schemaTypeForControl(WidgetControlKind control) {
    switch (control) {
    case WidgetControlKind::Bool:
      return schema::WidgetSettingType::Bool;
    case WidgetControlKind::Int:
      return schema::WidgetSettingType::Int;
    case WidgetControlKind::Double:
      return schema::WidgetSettingType::Double;
    case WidgetControlKind::OptionalDouble:
      return schema::WidgetSettingType::OptionalDouble;
    case WidgetControlKind::String:
    case WidgetControlKind::File:
    case WidgetControlKind::Folder:
    case WidgetControlKind::Glyph:
      return schema::WidgetSettingType::String;
    case WidgetControlKind::StringList:
      return schema::WidgetSettingType::StringList;
    case WidgetControlKind::StringMap:
      return schema::WidgetSettingType::StringMap;
    case WidgetControlKind::Select:
      return schema::WidgetSettingType::Enum;
    case WidgetControlKind::ColorSpec:
      return schema::WidgetSettingType::Color;
    }
    return schema::WidgetSettingType::String;
  }

  namespace {

    using i18n::tr;

    std::optional<scripting::ResolvedPluginEntry>
    resolvePluginWidget(std::string_view type, scripting::PluginRegistry* pluginRegistry = nullptr);

    struct TypedWidgetDefinitionProjection {
      std::string_view (*type)();
      schema::WidgetSettingSchema (*schemaFields)();
      std::vector<WidgetSettingSpec> (*presentedSettingSpecs)();
      const std::vector<pollen::desktop::bar::WidgetCommonSettingOverride>& (*commonOverrides)();
      std::optional<std::string> (*validateConfig)(const WidgetConfig* config);
    };

    template <auto DefinitionAccessor> auto resolveProjectedOptions(const WidgetConfig* config) {
      const auto& definition = DefinitionAccessor();
      if constexpr (requires { definition.resolve(config, definition.type); }) {
        return definition.resolve(config, definition.type);
      } else {
        using Definition = std::remove_cvref_t<decltype(definition)>;
        return definition.resolve(config, definition.type, typename Definition::ContextType{});
      }
    }

    template <auto DefinitionAccessor> constexpr TypedWidgetDefinitionProjection projectWidgetDefinition() {
      return TypedWidgetDefinitionProjection{
          .type = [] { return DefinitionAccessor().type; },
          .schemaFields = [] { return DefinitionAccessor().schemaFields(); },
          .presentedSettingSpecs = [] { return DefinitionAccessor().presentedSettingSpecs(); },
          .commonOverrides = [] -> const std::vector<pollen::desktop::bar::WidgetCommonSettingOverride>& {
            return DefinitionAccessor().commonOverrides;
          },
          .validateConfig = [](const WidgetConfig* config) -> std::optional<std::string> {
            const auto& definition = DefinitionAccessor();
            return definition.validateOptions
                ? definition.validateOptions(resolveProjectedOptions<DefinitionAccessor>(config))
                : std::nullopt;
          },
      };
    }

    constexpr std::array kTypedWidgetDefinitions{
        projectWidgetDefinition<activeWindowWidgetDefinition>(),
        projectWidgetDefinition<audioVisualizerWidgetDefinition>(),
        projectWidgetDefinition<batteryWidgetDefinition>(),
        projectWidgetDefinition<bluetoothWidgetDefinition>(),
        projectWidgetDefinition<brightnessWidgetDefinition>(),
        projectWidgetDefinition<caffeineWidgetDefinition>(),
        projectWidgetDefinition<clipboardWidgetDefinition>(),
        projectWidgetDefinition<clockWidgetDefinition>(),
        projectWidgetDefinition<colorPickerWidgetDefinition>(),
        projectWidgetDefinition<controlCenterWidgetDefinition>(),
        projectWidgetDefinition<customButtonWidgetDefinition>(),
        projectWidgetDefinition<keyboardLayoutWidgetDefinition>(),
        projectWidgetDefinition<launcherWidgetDefinition>(),
        projectWidgetDefinition<lockKeysWidgetDefinition>(),
        projectWidgetDefinition<mediaWidgetDefinition>(),
        projectWidgetDefinition<networkWidgetDefinition>(),
        projectWidgetDefinition<nightlightWidgetDefinition>(),
        projectWidgetDefinition<notificationWidgetDefinition>(),
        projectWidgetDefinition<powerProfileWidgetDefinition>(),
        projectWidgetDefinition<privacyWidgetDefinition>(),
        projectWidgetDefinition<screenshotWidgetDefinition>(),
        projectWidgetDefinition<sessionWidgetDefinition>(),
        projectWidgetDefinition<settingsWidgetDefinition>(),
        projectWidgetDefinition<spacerWidgetDefinition>(),
        projectWidgetDefinition<sysmonWidgetDefinition>(),
        projectWidgetDefinition<dockWidgetDefinition>(),
        projectWidgetDefinition<textWidgetDefinition>(),
        projectWidgetDefinition<themeModeWidgetDefinition>(),
        projectWidgetDefinition<trayWidgetDefinition>(),
        projectWidgetDefinition<volumeWidgetDefinition>(),
        projectWidgetDefinition<wallpaperWidgetDefinition>(),
        projectWidgetDefinition<weatherWidgetDefinition>(),
        projectWidgetDefinition<workspacesWidgetDefinition>(),
    };

    const TypedWidgetDefinitionProjection* findTypedWidgetDefinitionProjection(std::string_view type) {
      const auto* projection =
          std::ranges::find_if(kTypedWidgetDefinitions, [type](const TypedWidgetDefinitionProjection& candidate) {
            return candidate.type() == type;
          });
      return projection != kTypedWidgetDefinitions.end() ? &*projection : nullptr;
    }

    // Applies a definition's common-setting overrides. A key that names no common
    // setting is a definition bug, not a silent no-op.
    void applyCommonOverrides(
        std::vector<WidgetSettingSpec>& commonSpecs,
        const std::vector<pollen::desktop::bar::WidgetCommonSettingOverride>& overrides, std::string_view type
    ) {
      for (const auto& entry : overrides) {
        const auto spec = std::ranges::find_if(commonSpecs, [&entry](const WidgetSettingSpec& candidate) {
          return candidate.schema.key == entry.key;
        });
        if (spec == commonSpecs.end()) {
          throw std::logic_error(
              std::format("widget definition '{}' overrides unknown common setting '{}'", type, entry.key)
          );
        }
        if (entry.defaultValue.has_value()) {
          spec->schema.defaultValue = *entry.defaultValue;
        }
        if (!entry.descriptionKey.empty()) {
          spec->descriptionKey = std::string(entry.descriptionKey);
        }
        if (entry.visibleWhen.has_value() && entry.replaceVisibleWhen.has_value()) {
          throw std::logic_error(
              std::format(
                  "widget definition '{}' common override '{}' both refines and replaces visibility", type, entry.key
              )
          );
        }
        if (entry.replaceVisibleWhen.has_value()) {
          spec->visibleWhen = entry.replaceVisibleWhen;
        } else if (entry.visibleWhen.has_value()) {
          if (!entry.visibleWhen->any.empty()) {
            throw std::logic_error(
                std::format(
                    "widget definition '{}' common override '{}' declares alternatives; refinements are 'all' only",
                    type, entry.key
                )
            );
          }
          auto refined = spec->visibleWhen.value_or(WidgetSettingVisibility{});
          refined.all.insert(refined.all.end(), entry.visibleWhen->all.begin(), entry.visibleWhen->all.end());
          spec->visibleWhen = std::move(refined);
        }
      }
    }

    constexpr auto kBuiltInWidgetTypes = std::to_array<std::string_view>({"active_window", "audio_visualizer",
                                                                          "battery",       "bluetooth",
                                                                          "brightness",    "clock",
                                                                          "color_picker",  "control-center",
                                                                          "clipboard",     "custom_button",
                                                                          "caffeine",      "keyboard_layout",
                                                                          "launcher",      "lock_keys",
                                                                          "media",         "network",
                                                                          "nightlight",    "notifications",
                                                                          "power_profile", "privacy",
                                                                          "screenshot",    "session",
                                                                          "settings",      "spacer",
                                                                          "sysmon",        "dock",
                                                                          "text",          "theme_mode",
                                                                          "tray",          "volume",
                                                                          "wallpaper",     "weather",
                                                                          "workspaces"});

    // Resolve a widget `type` to a plugin [[widget]] entry, or nullopt for built-ins.
    std::optional<scripting::ResolvedPluginEntry>
    resolvePluginWidget(std::string_view type, scripting::PluginRegistry* pluginRegistry) {
      auto& registry = pluginRegistry != nullptr ? *pluginRegistry : scripting::PluginRegistry::instance();
      registry.ensureScanned();
      auto entry = registry.resolve(type);
      if (entry.has_value() && entry->entry->kind == scripting::PluginEntryKind::Widget) {
        return entry;
      }
      return std::nullopt;
    }

    // Display label for a plugin [[widget]] entry: the plugin name, plus the
    // entry id when the plugin ships more than one widget so same-plugin
    // widgets stay distinguishable.
    std::string pluginWidgetDisplayLabel(const scripting::ResolvedPluginEntry& entry) {
      if (entry.manifest->name.empty()) {
        return entry.fullId();
      }
      const auto widgetEntries = std::ranges::count_if(entry.manifest->entries, [](const scripting::PluginEntry& e) {
        return e.kind == scripting::PluginEntryKind::Widget;
      });
      if (widgetEntries > 1) {
        return entry.manifest->name + " · " + entry.entry->id;
      }
      return entry.manifest->name;
    }

    WidgetSettingSpec
    baseSpec(std::string_view key, WidgetControlKind control, WidgetSettingValue defaultValue, bool advanced) {
      WidgetSettingSpec spec;
      spec.schema.key = std::string(key);
      spec.schema.type = schemaTypeForControl(control);
      spec.schema.defaultValue = std::move(defaultValue);
      spec.control = control;
      spec.labelKey = std::string("settings.widgets.settings.") + i18n::keySegment(key) + ".label";
      spec.descriptionKey = std::string("settings.widgets.settings.") + i18n::keySegment(key) + ".description";
      spec.advanced = advanced;
      return spec;
    }

    WidgetSettingSpec withGroup(WidgetSettingSpec spec, std::string_view group) {
      spec.group = group;
      return spec;
    }

    WidgetSettingSpec boolSpec(std::string_view key, bool defaultValue, bool advanced = false) {
      return baseSpec(key, WidgetControlKind::Bool, defaultValue, advanced);
    }

    WidgetSettingSpec intSpec(
        std::string_view key, std::int64_t defaultValue, double minValue, double maxValue, double step = 1.0,
        bool advanced = false
    ) {
      auto spec = baseSpec(key, WidgetControlKind::Int, defaultValue, advanced);
      spec.schema.minValue = minValue;
      spec.schema.maxValue = maxValue;
      spec.schema.step = step;
      return spec;
    }

    WidgetSettingSpec doubleSpec(
        std::string_view key, double defaultValue, double minValue, double maxValue, double step = 1.0,
        bool advanced = false
    ) {
      auto spec = baseSpec(key, WidgetControlKind::Double, defaultValue, advanced);
      spec.schema.minValue = minValue;
      spec.schema.maxValue = maxValue;
      spec.schema.step = step;
      return spec;
    }

    WidgetSettingSpec
    optionalDoubleSpec(std::string_view key, double minValue, double maxValue, bool advanced = false) {
      auto spec = baseSpec(key, WidgetControlKind::OptionalDouble, 0.0, advanced);
      spec.schema.minValue = minValue;
      spec.schema.maxValue = maxValue;
      return spec;
    }

    WidgetSettingSpec colorSpec(std::string_view key, std::string defaultValue = {}, bool advanced = false) {
      return baseSpec(key, WidgetControlKind::ColorSpec, std::move(defaultValue), advanced);
    }

    WidgetSettingSpec stringMapSpec(std::string_view key, bool advanced = false) {
      return baseSpec(key, WidgetControlKind::StringMap, WidgetSettingStringMap{}, advanced);
    }

    WidgetSettingSpec selectSpec(
        std::string_view key, std::string defaultValue, std::vector<WidgetSettingSelectOption> options,
        bool advanced = false
    ) {
      auto spec = baseSpec(key, WidgetControlKind::Select, std::move(defaultValue), advanced);
      for (const auto& option : options) {
        spec.schema.enumValues.push_back(option.value);
      }
      spec.options = std::move(options);
      return spec;
    }

  } // namespace

  bool isBuiltInWidgetType(std::string_view type) { return std::ranges::contains(kBuiltInWidgetTypes, type); }

  std::optional<std::string> validateWidgetSemantics(std::string_view type, const WidgetConfig* config) {
    const auto* projection = findTypedWidgetDefinitionProjection(type);
    return projection != nullptr ? projection->validateConfig(config) : std::nullopt;
  }

  std::vector<PluginWidgetInfo> pluginWidgets() {
    auto& registry = scripting::PluginRegistry::instance();
    registry.ensureScanned();
    std::vector<PluginWidgetInfo> widgets;
    for (const auto& entry : registry.entriesOfKind(scripting::PluginEntryKind::Widget)) {
      widgets.push_back({
          .type = entry.fullId(),
          .label = pluginWidgetDisplayLabel(entry),
          .icon = entry.manifest->icon.empty() ? "apps" : entry.manifest->icon,
      });
    }
    return widgets;
  }

  std::vector<WidgetSettingSpec> commonWidgetSettingSpecs(std::string_view shellFontFamily, bool populateFontCatalogs) {
    const WidgetSettingVisibility capsuleOn{"capsule", {"true"}};

    auto enabled = boolSpec("enabled", true);
    enabled.visibleInInspector = false;
    auto anchor = withGroup(boolSpec("anchor", false, true), "behavior");
    auto interactive = withGroup(boolSpec("interactive", true), "behavior");
    // Non-interactive widgets never show tooltips.
    auto showTooltip = withGroup(boolSpec("show_tooltip", true), "behavior");
    showTooltip.schema.inheritsFromBar = true;
    showTooltip.visibleWhen = WidgetSettingVisibility{"interactive", {"true"}};
    auto scale = withGroup(doubleSpec("scale", 1.0, 0.2, 2.5, 0.05), "size-text");
    auto fontScale = withGroup(doubleSpec("font_scale", 1.0, 0.2, 2.5, 0.01), "size-text");
    auto widgetColor = withGroup(colorSpec("color", {}, true), "colors");
    auto widgetIconColor = withGroup(colorSpec("icon_color", {}, true), "colors");
    std::vector<WidgetSettingSelectOption> fontWeightOptions;
    if (populateFontCatalogs) {
      fontWeightOptions =
          buildLabelFontWeightSelectOptions(shellFontFamily, FontWeightSelectKind::WidgetInheritDefault);
    } else {
      fontWeightOptions.push_back({"", "settings.options.font-weight.default"});
      for (const FontWeightI18nOption& option : kFontWeightOptions) {
        fontWeightOptions.push_back({std::to_string(static_cast<int>(option.weight)), std::string(option.labelKey)});
      }
    }
    auto fontWeight = withGroup(selectSpec("font_weight", "", std::move(fontWeightOptions), true), "size-text");
    fontWeight.integerValue = true;

    auto customLabel = withGroup(baseSpec("custom_label", WidgetControlKind::String, std::string{}, false), "content");
    auto showGlyph = withGroup(boolSpec("show_glyph", true), "content");

    // Font picker rendered as a filterable search picker but validated as a free string: a font configured
    // elsewhere but absent here must still load. Empty value = inherit the bar/shell font.
    auto fontFamily = baseSpec("font_family", WidgetControlKind::Select, std::string{}, true);
    fontFamily.schema.type = schema::WidgetSettingType::String;
    if (populateFontCatalogs) {
      fontFamily.options = buildFontFamilySelectOptions();
    }
    fontFamily.literalLabels = true;
    fontFamily = withGroup(std::move(fontFamily), "size-text");

    auto capsuleToggle = withGroup(boolSpec("capsule", false), "capsule");
    capsuleToggle.schema.inheritsFromBar = true;
    auto capsuleFill = withGroup(colorSpec("capsule_fill", "", true), "capsule");
    capsuleFill.visibleWhen = capsuleOn;

    auto capsuleBorder = withGroup(colorSpec("capsule_border", {}, true), "capsule");
    capsuleBorder.visibleWhen = capsuleOn;

    const auto& borderWidthRange = pollen::desktop::config::schema::kBarCapsuleBorderWidthRange;
    auto capsuleBorderWidth = withGroup(
        doubleSpec(
            "capsule_border_width", static_cast<double>(Style::borderWidth), static_cast<double>(*borderWidthRange.min),
            static_cast<double>(*borderWidthRange.max), static_cast<double>(*borderWidthRange.step)
        ),
        "capsule"
    );
    capsuleBorderWidth.visibleWhen = capsuleOn;

    auto capsuleForeground = withGroup(colorSpec("capsule_foreground", {}, true), "capsule");
    capsuleForeground.visibleWhen = capsuleOn;

    auto capsulePadding = withGroup(
        intSpec("capsule_padding", static_cast<std::int64_t>(Style::barCapsulePadding), 0.0, 48.0, 1.0), "capsule"
    );
    capsulePadding.visibleWhen = capsuleOn;
    auto capsuleRadius = withGroup(optionalDoubleSpec("capsule_radius", 0.0, 80.0), "capsule");
    capsuleRadius.visibleWhen = capsuleOn;
    auto capsuleOpacity = withGroup(doubleSpec("capsule_opacity", 1.0, 0.0, 1.0, 0.01), "capsule");
    capsuleOpacity.visibleWhen = capsuleOn;

    // Gesture -> action bindings. Reaches every widget type, including those without a typed
    // definition and plugin widgets, because this list is merged into all of them.
    // Non-interactive widgets ignore pointer input, so gesture bindings are irrelevant.
    auto actions = withGroup(stringMapSpec("actions"), "actions");
    auto scrollRepeat = withGroup(
        selectSpec(
            "scroll_repeat", "auto",
            {{"auto", "settings.widgets.options.auto"},
             {"gesture", "settings.widgets.options.scroll-gesture"},
             {"steps", "settings.widgets.options.scroll-steps"}}
        ),
        "behavior"
    );
    scrollRepeat.visibleWhen = WidgetSettingVisibility{"interactive", {"true"}};
    actions.visibleWhen = WidgetSettingVisibility{"interactive", {"true"}};

    // Declaration order is section order: the editor coalesces by group in first-appearance order.
    return {
        std::move(enabled),        std::move(customLabel),        std::move(showGlyph),
        std::move(widgetColor),    std::move(widgetIconColor),    std::move(scale),
        std::move(fontScale),      std::move(fontFamily),         std::move(fontWeight),
        std::move(capsuleToggle),  std::move(capsuleRadius),      std::move(capsuleFill),
        std::move(capsuleBorder),  std::move(capsuleBorderWidth), std::move(capsuleForeground),
        std::move(capsulePadding), std::move(capsuleOpacity),     std::move(anchor),
        std::move(interactive),    std::move(showTooltip),        std::move(scrollRepeat),
        std::move(actions),
    };
  }

  namespace {

    // The gesture-actions spec carries this type's resolved defaults so the editor can show what
    // each gesture already does, rather than a column of blanks.
    void applyGestureActionDefaults(
        std::vector<WidgetSettingSpec>& specs, std::string_view type, const WidgetConfig* config
    ) {
      const auto it = std::ranges::find(specs, "actions", [](const WidgetSettingSpec& spec) {
        return std::string_view(spec.schema.key);
      });
      if (it != specs.end()) {
        it->schema.defaultValue = pollen::desktop::bar::defaultActionsForType(type, config);
      }
    }

  } // namespace

  namespace {

    std::vector<WidgetSettingSpec> typeWidgetSettingSpecs(
        std::string_view type, const WidgetConfig* config, std::string_view shellFontFamily, bool populateFontCatalogs
    ) {
      std::vector<WidgetSettingSpec> specs;
      const auto* projection = findTypedWidgetDefinitionProjection(type);
      auto commonSpecs = commonWidgetSettingSpecs(shellFontFamily, populateFontCatalogs);
      if (projection != nullptr) {
        applyCommonOverrides(commonSpecs, projection->commonOverrides(), type);
        const auto typedFields = projection->schemaFields();
        std::erase_if(commonSpecs, [&](const WidgetSettingSpec& spec) {
          return std::ranges::contains(typedFields, spec.schema.key, &schema::WidgetSettingField::key);
        });
      }

      if (projection != nullptr) {
        specs = projection->presentedSettingSpecs();
      }

      specs.insert(
          specs.end(), std::make_move_iterator(commonSpecs.begin()), std::make_move_iterator(commonSpecs.end())
      );
      applyGestureActionDefaults(specs, type, config);
      return specs;
    }

  } // namespace

  std::vector<WidgetSettingSpec> widgetSettingSpecs(
      std::string_view type, const WidgetConfig* config, std::string_view shellFontFamily, bool populateFontCatalogs
  ) {
    if (auto pw = resolvePluginWidget(type)) {
      scripting::PluginTranslationCatalog translations;
      translations.load(pw->pluginDir);
      std::vector<WidgetSettingSpec> specs = manifestSettingSpecs(pw->entry->settings, &translations);
      // Host-owned gate for pointer-axis / onScroll handlers (same key as built-in widgets).
      specs.push_back(boolSpec("enable_scroll", true));
      auto commonSpecs = commonWidgetSettingSpecs(shellFontFamily, populateFontCatalogs);
      specs.insert(
          specs.end(), std::make_move_iterator(commonSpecs.begin()), std::make_move_iterator(commonSpecs.end())
      );
      applyGestureActionDefaults(specs, type, config);
      return specs;
    }
    return typeWidgetSettingSpecs(type, config, shellFontFamily, populateFontCatalogs);
  }

  std::optional<WidgetSettingSpec> findWidgetSettingSpec(std::string_view widgetType, std::string_view settingKey) {
    return findWidgetSettingSpec(widgetType, settingKey, nullptr);
  }

  std::optional<WidgetSettingSpec>
  findWidgetSettingSpec(std::string_view widgetType, std::string_view settingKey, const WidgetConfig* config) {
    const std::string key(settingKey);
    for (const auto& spec : widgetSettingSpecs(widgetType, config, "sans-serif")) {
      if (spec.schema.key == key) {
        return spec;
      }
    }
    return std::nullopt;
  }

  namespace {

    std::optional<schema::WidgetSettingSchema> typedWidgetSettingSchema(std::string_view type) {
      const auto* projection = findTypedWidgetDefinitionProjection(type);
      if (projection == nullptr) {
        return std::nullopt;
      }

      auto fields = projection->schemaFields();
      auto common = commonWidgetSettingSpecs("sans-serif", false);
      applyCommonOverrides(common, projection->commonOverrides(), type);
      std::erase_if(common, [&](const WidgetSettingSpec& spec) {
        return std::ranges::contains(fields, spec.schema.key, &schema::WidgetSettingField::key);
      });
      std::ranges::transform(common, std::back_inserter(fields), [](const WidgetSettingSpec& spec) {
        return spec.schema;
      });
      return fields;
    }

  } // namespace

  pollen::desktop::config::schema::WidgetSettingSchema widgetSettingSchema(std::string_view type) {
    if (auto fields = typedWidgetSettingSchema(type)) {
      return std::move(*fields);
    }
    pollen::desktop::config::schema::WidgetSettingSchema out;
    for (const auto& spec : widgetSettingSpecs(type, nullptr, "sans-serif", false)) {
      out.push_back(spec.schema);
    }
    return out;
  }

  pollen::desktop::config::schema::WidgetSettingSchema
  widgetSettingSchema(std::string_view type, const WidgetConfig* config, scripting::PluginRegistry* pluginRegistry) {
    pollen::desktop::config::schema::WidgetSettingSchema out;
    if (auto pluginEntry = resolvePluginWidget(type, pluginRegistry)) {
      for (const auto& spec : manifestSettingSpecs(pluginEntry->entry->settings)) {
        out.push_back(spec.schema);
      }
      // Host-owned scroll gate (same key as built-in scroll-capable widgets).
      out.push_back(
          schema::WidgetSettingField{
              .key = "enable_scroll",
              .type = schema::WidgetSettingType::Bool,
              .defaultValue = true,
          }
      );
      // Generic bar-widget settings (scale, color, anchor, capsule_*, gestures, ...) are applied to
      // plugin widgets at runtime too, so keep this schema in sync with widgetSettingSpecs().
      for (const auto& spec : commonWidgetSettingSpecs("sans-serif", false)) {
        out.push_back(spec.schema);
      }
      return out;
    }
    if (auto fields = typedWidgetSettingSchema(type)) {
      return std::move(*fields);
    }
    for (const auto& spec : widgetSettingSpecs(type, config, "sans-serif", false)) {
      out.push_back(spec.schema);
    }
    return out;
  }

  std::optional<pollen::desktop::config::schema::WidgetSettingField>
  findWidgetSettingField(std::string_view widgetType, std::string_view settingKey) {
    if (auto fields = typedWidgetSettingSchema(widgetType)) {
      const auto field = std::ranges::find(*fields, settingKey, &schema::WidgetSettingField::key);
      return field != fields->end() ? std::optional<schema::WidgetSettingField>(*field) : std::nullopt;
    }
    if (const auto spec = findWidgetSettingSpec(widgetType, settingKey)) {
      return spec->schema;
    }
    return std::nullopt;
  }

} // namespace settings
