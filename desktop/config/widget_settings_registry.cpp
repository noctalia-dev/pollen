#include "config/widget_settings_registry.h"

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
#include "shell/bar/widgets/recorder_widget_definition.h"
#include "shell/bar/widgets/screenshot_widget_definition.h"
#include "shell/bar/widgets/session_widget_definition.h"
#include "shell/bar/widgets/settings_widget_definition.h"
#include "shell/bar/widgets/spacer_widget_definition.h"
#include "shell/bar/widgets/sysmon/definition.h"
#include "shell/bar/widgets/text_widget_definition.h"
#include "shell/bar/widgets/theme_mode_widget_definition.h"
#include "shell/bar/widgets/tray_widget_definition.h"
#include "shell/bar/widgets/volume_widget_definition.h"
#include "shell/bar/widgets/wallpaper_widget_definition.h"
#include "shell/bar/widgets/weather_widget_definition.h"
#include "shell/bar/widgets/workspaces/definition.h"
#include "system/directory_scanner.h"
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
      std::string_view icon;
      std::array<std::string_view, 5> essential;
      WidgetCapabilities capabilities;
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

    template <auto DefinitionAccessor>
    constexpr TypedWidgetDefinitionProjection projectWidgetDefinition(
        std::string_view icon, std::array<std::string_view, 5> essential, WidgetCapabilities capabilities = {}
    ) {
      return TypedWidgetDefinitionProjection{
          .icon = icon,
          .essential = essential,
          .capabilities = capabilities,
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

    constexpr std::array<std::string_view, 5> buttonFields{"glyph", "custom_image", "custom_label"};
    constexpr std::array<std::string_view, 5> indicatorFields{"custom_label", "show_glyph"};
    constexpr std::array kTypedWidgetDefinitions{
        projectWidgetDefinition<activeWindowWidgetDefinition>(
            "app-window", {"display", "max_length", "title_scroll", "icon_size"}
        ),
        projectWidgetDefinition<audioVisualizerWidgetDefinition>(
            "wave-sine", {"width", "bands", "show_wave"}, {.text = false, .icon = false}
        ),
        projectWidgetDefinition<batteryWidgetDefinition>(
            "battery", {"device", "display_mode", "show_label", "label_content"}
        ),
        projectWidgetDefinition<bluetoothWidgetDefinition>(
            "bluetooth", {"show_label", "hide_when_no_connected_device"}
        ),
        projectWidgetDefinition<brightnessWidgetDefinition>(
            "sun", {"show_glyph", "show_label", "show_when_unavailable"}
        ),
        projectWidgetDefinition<caffeineWidgetDefinition>("coffee", indicatorFields),
        projectWidgetDefinition<clipboardWidgetDefinition>("clipboard", buttonFields),
        projectWidgetDefinition<clockWidgetDefinition>(
            "clock", {"format", "timezone", "vertical_format"}, {.icon = false}
        ),
        projectWidgetDefinition<colorPickerWidgetDefinition>("color-picker", buttonFields),
        projectWidgetDefinition<controlCenterWidgetDefinition>("adjustments-horizontal", buttonFields),
        projectWidgetDefinition<customButtonWidgetDefinition>("click", {"label", "glyph", "custom_image", "tooltip"}),
        projectWidgetDefinition<keyboardLayoutWidgetDefinition>(
            "keyboard", {"display", "show_label", "show_glyph", "hide_when_single_layout"}
        ),
        projectWidgetDefinition<launcherWidgetDefinition>("apps", buttonFields),
        projectWidgetDefinition<lockKeysWidgetDefinition>(
            "lock", {"show_caps_lock", "show_num_lock", "show_scroll_lock", "display"}
        ),
        projectWidgetDefinition<mediaWidgetDefinition>(
            "music", {"hide_artist", "hide_album_art", "show_progress", "hide_when_no_media"}
        ),
        projectWidgetDefinition<networkWidgetDefinition>("wifi", {"show_label", "vpn_status", "show_vpn_label"}),
        projectWidgetDefinition<nightlightWidgetDefinition>("moon", indicatorFields),
        projectWidgetDefinition<notificationWidgetDefinition>("bell", {"hide_when_no_unread", "custom_label"}),
        projectWidgetDefinition<powerProfileWidgetDefinition>("bolt", indicatorFields),
        projectWidgetDefinition<privacyWidgetDefinition>(
            "shield-lock", {"hide_inactive", "icon_spacing"}, {.text = false}
        ),
        projectWidgetDefinition<recorderWidgetDefinition>("video", {"hide_inactive", "show_glyph"}),
        projectWidgetDefinition<replayWidgetDefinition>("history", {"hide_inactive", "show_glyph"}),
        projectWidgetDefinition<screenshotWidgetDefinition>("camera", buttonFields),
        projectWidgetDefinition<sessionWidgetDefinition>("power", buttonFields),
        projectWidgetDefinition<settingsWidgetDefinition>("settings", buttonFields),
        projectWidgetDefinition<spacerWidgetDefinition>(
            "space", {"length", "expand"}, {.text = false, .icon = false, .actions = false}
        ),
        projectWidgetDefinition<sysmonWidgetDefinition>(
            "chart-line", {"stat", "visualization", "show_value", "show_glyph"}
        ),
        projectWidgetDefinition<dockWidgetDefinition>(
            "layout-bottombar", {"pinned", "show_running", "combine_by_app", "appearance"}
        ),
        projectWidgetDefinition<textWidgetDefinition>("typography", {"text", "font.scale", "color"}, {.icon = false}),
        projectWidgetDefinition<themeModeWidgetDefinition>("sun-moon", indicatorFields),
        projectWidgetDefinition<trayWidgetDefinition>(
            "dots", {"drawer", "pinned", "hidden", "hide_passive"}, {.text = false}
        ),
        projectWidgetDefinition<volumeWidgetDefinition>("volume", {"device", "show_glyph", "show_label"}),
        projectWidgetDefinition<wallpaperWidgetDefinition>("photo", buttonFields),
        projectWidgetDefinition<weatherWidgetDefinition>("cloud", {"show_condition", "show_temperature", "max_length"}),
        projectWidgetDefinition<workspacesWidgetDefinition>(
            "layers-subtract", {"style", "show_labels", "show_icons", "hide_when_empty"}
        ),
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

    WidgetSettingSpec baseSpec(std::string_view key, WidgetControlKind control, WidgetSettingValue defaultValue) {
      WidgetSettingSpec spec;
      spec.schema.key = std::string(key);
      spec.schema.type = schemaTypeForControl(control);
      spec.schema.defaultValue = std::move(defaultValue);
      spec.control = control;
      spec.labelKey = std::string("settings.widgets.settings.") + i18n::keySegment(key) + ".label";
      spec.descriptionKey = std::string("settings.widgets.settings.") + i18n::keySegment(key) + ".description";
      spec.schema.defaultValueCountsAsOverride = key.starts_with("background.") && key != "background.enabled";
      return spec;
    }

    WidgetSettingSpec withGroup(WidgetSettingSpec spec, std::string_view group) {
      spec.group = group;
      return spec;
    }

    WidgetSettingSpec boolSpec(std::string_view key, bool defaultValue) {
      return baseSpec(key, WidgetControlKind::Bool, defaultValue);
    }

    WidgetSettingSpec
    intSpec(std::string_view key, std::int64_t defaultValue, double minValue, double maxValue, double step = 1.0) {
      auto spec = baseSpec(key, WidgetControlKind::Int, defaultValue);
      spec.schema.minValue = minValue;
      spec.schema.maxValue = maxValue;
      spec.schema.step = step;
      return spec;
    }

    WidgetSettingSpec
    doubleSpec(std::string_view key, double defaultValue, double minValue, double maxValue, double step = 1.0) {
      auto spec = baseSpec(key, WidgetControlKind::Double, defaultValue);
      spec.schema.minValue = minValue;
      spec.schema.maxValue = maxValue;
      spec.schema.step = step;
      return spec;
    }

    WidgetSettingSpec optionalDoubleSpec(std::string_view key, double minValue, double maxValue) {
      auto spec = baseSpec(key, WidgetControlKind::OptionalDouble, 0.0);
      spec.schema.minValue = minValue;
      spec.schema.maxValue = maxValue;
      return spec;
    }

    WidgetSettingSpec colorSpec(std::string_view key) {
      return baseSpec(key, WidgetControlKind::ColorSpec, std::string{});
    }

    WidgetSettingSpec stringMapSpec(std::string_view key) {
      return baseSpec(key, WidgetControlKind::StringMap, WidgetSettingStringMap{});
    }

    WidgetSettingSpec
    selectSpec(std::string_view key, std::string defaultValue, std::vector<WidgetSettingSelectOption> options) {
      auto spec = baseSpec(key, WidgetControlKind::Select, std::move(defaultValue));
      for (const auto& option : options) {
        spec.schema.enumValues.push_back(option.value);
      }
      spec.options = std::move(options);
      return spec;
    }

  } // namespace

  bool isBuiltInWidgetType(std::string_view type) { return findTypedWidgetDefinitionProjection(type) != nullptr; }

  std::optional<std::string> validateWidgetSemantics(std::string_view type, const WidgetConfig* config) {
    const auto* projection = findTypedWidgetDefinitionProjection(type);
    return projection != nullptr ? projection->validateConfig(config) : std::nullopt;
  }

  std::vector<WidgetTypeInfo> widgetTypes() {
    auto& registry = scripting::PluginRegistry::instance();
    registry.ensureScanned();
    std::vector<WidgetTypeInfo> widgets;
    widgets.reserve(kTypedWidgetDefinitions.size());
    for (const auto& widget : kTypedWidgetDefinitions) {
      const auto type = widget.type();
      widgets.push_back({
          .type = std::string(type),
          .label = tr("settings.widgets.names." + i18n::keySegment(type)),
          .icon = std::string(widget.icon),
          .capabilities = widget.capabilities,
      });
    }
    for (const auto& entry : registry.entriesOfKind(scripting::PluginEntryKind::Widget)) {
      widgets.push_back({
          .type = entry.fullId(),
          .label = pluginWidgetDisplayLabel(entry),
          .icon = entry.manifest->icon.empty() ? "apps" : entry.manifest->icon,
          .capabilities = entry.entry->widgetCapabilities,
          .plugin = true,
      });
    }
    return widgets;
  }

  std::vector<WidgetSettingSpec> commonWidgetSettingSpecs() {
    const WidgetSettingVisibility backgroundOn{"background.enabled", {"true"}};

    auto enabled = withGroup(boolSpec("enabled", true), "header");
    auto anchor = withGroup(boolSpec("anchor", false), "behavior");
    auto interactive = withGroup(boolSpec("interactive", true), "behavior");
    // Non-interactive widgets never show tooltips.
    auto showTooltip = withGroup(boolSpec("show_tooltip", true), "behavior");
    showTooltip.schema.inheritsFromBar = true;
    showTooltip.visibleWhen = WidgetSettingVisibility{"interactive", {"true"}};
    auto scale = withGroup(doubleSpec("scale", 1.0, 0.2, 2.5, 0.05), "appearance");
    auto fontScale = withGroup(doubleSpec("font.scale", 1.0, 0.2, 2.5, 0.01), "appearance");
    auto widgetColor = withGroup(colorSpec("color"), "appearance");
    auto widgetIconColor = withGroup(colorSpec("icon_color"), "appearance");
    auto fontFamily = withGroup(baseSpec("font.family", WidgetControlKind::String, std::string{}), "appearance");
    const auto& weightRange = pollen::desktop::config::schema::kFontWeightRange;
    auto fontWeight = withGroup(
        intSpec(
            "font.weight", BarFontConfig{}.weight, static_cast<double>(*weightRange.min),
            static_cast<double>(*weightRange.max), static_cast<double>(*weightRange.step)
        ),
        "appearance"
    );
    fontWeight.schema.defaultValueCountsAsOverride = true; // unset inherits the bar's weight
    auto fontItalic = withGroup(boolSpec("font.italic", false), "appearance");
    fontItalic.schema.inheritsFromBar = true;

    auto customLabel = withGroup(baseSpec("custom_label", WidgetControlKind::String, std::string{}), "appearance");
    auto showGlyph = withGroup(boolSpec("show_glyph", true), "appearance");

    auto backgroundToggle = withGroup(boolSpec("background.enabled", false), "background");
    backgroundToggle.schema.inheritsFromBar = true;
    auto backgroundFill = withGroup(colorSpec("background.color"), "background");
    backgroundFill.visibleWhen = backgroundOn;

    auto backgroundBorder = withGroup(colorSpec("background.border_color"), "background");
    backgroundBorder.visibleWhen = backgroundOn;

    const auto& borderWidthRange = pollen::desktop::config::schema::kBarWidgetBackgroundBorderWidthRange;
    auto backgroundBorderWidth = withGroup(
        doubleSpec(
            "background.border_width", static_cast<double>(Style::borderWidth),
            static_cast<double>(*borderWidthRange.min), static_cast<double>(*borderWidthRange.max),
            static_cast<double>(*borderWidthRange.step)
        ),
        "background"
    );
    backgroundBorderWidth.visibleWhen = backgroundOn;

    auto backgroundForeground = withGroup(colorSpec("background.foreground"), "background");
    backgroundForeground.visibleWhen = backgroundOn;

    auto backgroundPadding = withGroup(
        intSpec("background.padding", static_cast<std::int64_t>(Style::barWidgetBackgroundPadding), 0.0, 48.0, 1.0),
        "background"
    );
    backgroundPadding.visibleWhen = backgroundOn;
    auto backgroundRadius = withGroup(optionalDoubleSpec("background.radius", 0.0, 80.0), "background");
    backgroundRadius.visibleWhen = backgroundOn;
    auto backgroundOpacity = withGroup(doubleSpec("background.opacity", 1.0, 0.0, 1.0, 0.01), "background");
    backgroundOpacity.visibleWhen = backgroundOn;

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

    return {
        std::move(enabled),
        std::move(customLabel),
        std::move(showGlyph),
        std::move(widgetColor),
        std::move(widgetIconColor),
        std::move(scale),
        std::move(fontScale),
        std::move(fontFamily),
        std::move(fontWeight),
        std::move(fontItalic),
        std::move(backgroundToggle),
        std::move(backgroundRadius),
        std::move(backgroundFill),
        std::move(backgroundBorder),
        std::move(backgroundBorderWidth),
        std::move(backgroundForeground),
        std::move(backgroundPadding),
        std::move(backgroundOpacity),
        std::move(anchor),
        std::move(interactive),
        std::move(showTooltip),
        std::move(scrollRepeat),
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

    std::vector<WidgetSettingSpec> typeWidgetSettingSpecs(std::string_view type, const WidgetConfig* config) {
      std::vector<WidgetSettingSpec> specs;
      const auto* projection = findTypedWidgetDefinitionProjection(type);
      auto commonSpecs = commonWidgetSettingSpecs();
      if (projection != nullptr) {
        applyCommonOverrides(commonSpecs, projection->commonOverrides(), type);
        const auto typedFields = projection->schemaFields();
        std::erase_if(commonSpecs, [&](const WidgetSettingSpec& spec) {
          return std::ranges::contains(typedFields, spec.schema.key, &schema::WidgetSettingField::key);
        });
        specs = projection->presentedSettingSpecs();
        for (auto& spec : specs) {
          const auto& key = spec.schema.key;
          if (key == "custom_image") {
            spec.control = WidgetControlKind::File;
            spec.extensions = DirectoryScanner::imageExtensionFilter(true);
          } else if (key == "custom_image_colorize") {
            if (!spec.visibleWhen) {
              spec.visibleWhen.emplace();
            }
            spec.visibleWhen->all.push_back({.key = "custom_image", .nonEmpty = true});
          }
          if (key.starts_with("hide_when_") || key == "peek" || key == "peek_delay_ms" || key == "show_when_idle") {
            spec.group = "behavior";
          } else if (type == "media" && (key.ends_with("album_art") || key == "art_size" || key == "album_art_only")) {
            spec.group = "media.artwork";
          } else if (type == "sysmon" && (key.starts_with("network_") || key == "interface")) {
            spec.group = "sysmon.network";
          } else if (
              key == "glyph"
              || key.ends_with("_glyph")
              || key.ends_with("_glyphs")
              || key.starts_with("custom_image")
              || key == "glyph_position"
          ) {
            spec.group = "icons";
          } else if (
              spec.group == "colors"
              || (spec.group == "content"
                  && (key.ends_with("_color")
                      || key == "colorize_icons"
                      || key.ends_with("_size")
                      || key == "icon_spacing"))
          ) {
            spec.group = "appearance";
          }
        }
      }

      specs.insert(
          specs.end(), std::make_move_iterator(commonSpecs.begin()), std::make_move_iterator(commonSpecs.end())
      );
      if (projection) {
        auto next = specs.begin();
        for (const auto key : projection->essential) {
          if (key.empty()) {
            break;
          }
          const auto it = std::find_if(next, specs.end(), [key](const auto& spec) { return spec.schema.key == key; });
          if (it == specs.end()) {
            throw std::logic_error(std::format("widget '{}' has unknown essential setting '{}'", type, key));
          }
          it->group = "essential";
          std::rotate(next, it, it + 1);
          ++next;
        }
      }
      applyGestureActionDefaults(specs, type, config);
      return specs;
    }

  } // namespace

  std::vector<WidgetSettingSpec> widgetSettingSpecs(std::string_view type, const WidgetConfig* config) {
    if (auto pw = resolvePluginWidget(type)) {
      scripting::PluginTranslationCatalog translations;
      translations.load(pw->pluginDir);
      std::vector<WidgetSettingSpec> specs = manifestSettingSpecs(pw->entry->settings, &translations);
      // Host-owned gate for pointer-axis / onScroll handlers (same key as built-in widgets).
      auto scroll = withGroup(boolSpec("enable_scroll", true), "behavior");
      scroll.visibleWhen = WidgetSettingVisibility{"interactive", {"true"}};
      specs.push_back(std::move(scroll));
      auto commonSpecs = commonWidgetSettingSpecs();
      specs.insert(
          specs.end(), std::make_move_iterator(commonSpecs.begin()), std::make_move_iterator(commonSpecs.end())
      );
      applyGestureActionDefaults(specs, type, config);
      return specs;
    }
    return typeWidgetSettingSpecs(type, config);
  }

  std::optional<WidgetSettingSpec> findWidgetSettingSpec(std::string_view widgetType, std::string_view settingKey) {
    return findWidgetSettingSpec(widgetType, settingKey, nullptr);
  }

  std::optional<WidgetSettingSpec>
  findWidgetSettingSpec(std::string_view widgetType, std::string_view settingKey, const WidgetConfig* config) {
    const std::string key(settingKey);
    for (const auto& spec : widgetSettingSpecs(widgetType, config)) {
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
      auto common = commonWidgetSettingSpecs();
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
    for (const auto& spec : widgetSettingSpecs(type, nullptr)) {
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
      // Generic bar-widget settings (scale, color, anchor, background.*, gestures, ...) are applied to
      // plugin widgets at runtime too, so keep this schema in sync with widgetSettingSpecs().
      for (const auto& spec : commonWidgetSettingSpecs()) {
        out.push_back(spec.schema);
      }
      return out;
    }
    if (auto fields = typedWidgetSettingSchema(type)) {
      return std::move(*fields);
    }
    for (const auto& spec : widgetSettingSpecs(type, config)) {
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
