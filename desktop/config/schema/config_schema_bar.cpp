#include "config/config_types.h"
#include "config/schema/config_schema.h"
#include "config/schema/config_schema_fields.h"
#include "config/schema/diagnostics.h"
#include "config/schema/engine.h"
#include "config/schema/ranges.h"
#include "pollen-desktop-ipc/bar.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pollen::desktop::config::schema {

  namespace {
    // Clamp ranges shared by the concrete BarConfig fields and the parallel
    // optional BarMonitorOverride fields, declared once so the two schemas can't
    // drift apart.
    constexpr Range<std::int64_t> kBarThicknessRange{10, 120};
    constexpr Range<std::int64_t> kBarMarginRange{0, 4096};
    constexpr Range<std::int64_t> kBarPaddingRange{0, 80};
    constexpr Range<std::int64_t> kBarWidgetSpacingRange{0, 32};
    constexpr LengthRange kBarMarginEndsRange{.pixels = kBarMarginRange, .percent = kBarMarginEndsPercentRange};
    constexpr Range<float> kBarWidgetBackgroundThicknessRange{0.1F, 1.0F};
    constexpr Range<float> kBarScaleRange{0.5F, 4.0F};
    constexpr Range<float> kBarWidgetBackgroundPaddingRange{0.0F, 48.0F};
    constexpr Range<float> kBarWidgetBackgroundRadiusRangeF{0.0F, 80.0F};
    constexpr Range<double> kBarWidgetBackgroundPaddingRangeD{0.0, 48.0};
    constexpr Range<double> kBarWidgetBackgroundRadiusRangeD{0.0, 80.0};
    constexpr Range<double> kBarWidgetBackgroundOpacityRangeD{0.0, 1.0};

    const Schema<BarFontConfig>& barFontSchema() {
      static const Schema<BarFontConfig> s = {
          trimmedStringField(&BarFontConfig::family, "family"),
          field(&BarFontConfig::scale, "scale", kBarFontScaleRange),
          field(&BarFontConfig::weight, "weight", kFontWeightRange),
          field(&BarFontConfig::italic, "italic"),
      };
      return s;
    }

    const Schema<BarFontOverride>& barFontOverrideSchema() {
      static const Schema<BarFontOverride> s = {
          optionalTrimmedStringField(&BarFontOverride::family, "family"),
          optionalFloatField(&BarFontOverride::scale, "scale", kBarFontScaleRange),
          optionalIntField(&BarFontOverride::weight, "weight", kFontWeightRange),
          optionalBoolField(&BarFontOverride::italic, "italic"),
      };
      return s;
    }

    // The border_color pair: a bool "specified" flag plus an optional<ColorSpec>.
    // A present key (even empty) sets specified=true; an empty value means "no
    // outline" (nullopt). Emitted only when specified, as the color or empty string.
    template <typename Struct>
    Field<Struct> backgroundBorderField(
        std::optional<ColorSpec> Struct::* colorMember, bool Struct::* specifiedMember, std::string_view key
    ) {
      return custom<Struct>(
          key,
          [colorMember, specifiedMember,
           key](const toml::table& tbl, Struct& out, std::string_view parentPath, Diagnostics&) {
            if (!tbl.contains(key)) {
              return;
            }
            auto v = tbl[key].value<std::string>();
            if (!v) {
              throw std::runtime_error(joinPath(parentPath, key) + ": expected string ColorSpec");
            }
            out.*specifiedMember = true;
            if (StringUtils::trim(*v).empty()) {
              out.*colorMember = std::nullopt;
            } else {
              out.*colorMember = colorSpecFromConfigString(*v, joinPath(parentPath, key));
            }
          },
          [colorMember, specifiedMember, key](toml::table& tbl, const Struct& in) {
            if (in.*specifiedMember) {
              tbl.insert_or_assign(
                  key, (in.*colorMember).has_value() ? colorSpecToConfigString(*(in.*colorMember)) : std::string{}
              );
            }
          }
      );
    }

  } // namespace
  const Schema<BarGroup>& barGroupSchema() {
    static const Schema<BarGroup> background = {
        field(&BarGroup::backgroundEnabled, ipc::group::enabled),
        optionalColorField(&BarGroup::fill, ipc::group::color),
        backgroundBorderField(&BarGroup::border, &BarGroup::borderSpecified, ipc::group::borderColor),
        optionalFloatField(&BarGroup::borderWidth, ipc::group::borderWidth, kBarWidgetBackgroundBorderWidthRange),
        optionalColorField(&BarGroup::foreground, ipc::group::foreground),
        optionalFloatField(&BarGroup::padding, ipc::group::padding, kBarWidgetBackgroundPaddingRange),
        optionalFloatField(&BarGroup::radius, ipc::group::radius, kBarWidgetBackgroundRadiusRangeF),
        optionalFloatField(&BarGroup::opacity, ipc::group::opacity, kUnitRange),
    };
    static const Schema<BarGroup> s = {
        // id is trimmed; empty-id rows are dropped by the consuming keep predicate.
        custom<BarGroup>(
            ipc::group::id,
            [](const toml::table& tbl, BarGroup& out, std::string_view parentPath, Diagnostics& diag) {
              if (auto v = tbl[ipc::group::id].value<std::string>()) {
                out.id = StringUtils::trim(*v);
              } else {
                warnWrongType(tbl, ipc::group::id, parentPath, diag, "a string");
              }
            },
            [](toml::table& tbl, const BarGroup& in) { tbl.insert_or_assign(ipc::group::id, in.id); }
        ),
        field(&BarGroup::enabled, ipc::group::enabled),
        field(&BarGroup::members, ipc::group::members),
        subTable(ipc::group::background, background),
        field(&BarGroup::accordion, ipc::group::accordion),
        enumField(&BarGroup::accordionDirection, ipc::group::direction, kBarAccordionDirections),
        optionalIntField(&BarGroup::accordionDurationMs, ipc::group::duration, kBarGroupAccordionMsRange),
        optionalIntField(&BarGroup::accordionDelayMs, ipc::group::delay, kBarGroupAccordionMsRange),
        optionalIntField(&BarGroup::widgetSpacing, ipc::group::spacing),
    };
    return s;
  }
  namespace {

    // Bar layer accepts top|overlay|auto (concrete string member); anything else warns.
    Field<BarConfig> barLayerField() {
      return custom<BarConfig>(
                 "layer",
                 [](const toml::table& tbl, BarConfig& out, std::string_view parentPath, Diagnostics& diag) {
                   if (auto v = tbl["layer"].value<std::string>()) {
                     if (*v == "top" || *v == "overlay" || *v == "auto") {
                       out.layer = *v;
                     } else {
                       diag.warn(joinPath(parentPath, "layer"), "expected top, overlay, or auto, got \"" + *v + "\"");
                     }
                   } else {
                     warnWrongType(tbl, "layer", parentPath, diag, "a string");
                   }
                 },
                 [](toml::table& tbl, const BarConfig& in) { tbl.insert_or_assign("layer", in.layer); }
      ).constrained({.min = {}, .max = {}, .values = {"top", "overlay", "auto"}});
    }

    // radius seeds all four corners; per-corner keys below override it.
    Field<BarConfig> barRadiusField() {
      return custom<BarConfig>(
                 "radius",
                 [](const toml::table& tbl, BarConfig& out, std::string_view parentPath, Diagnostics& diag) {
                   if (auto v = tbl["radius"].value<std::int64_t>()) {
                     const auto r = static_cast<std::int32_t>(applyRange(*v, kBarRadiusRange));
                     out.radius = r;
                     out.radiusTopLeft = r;
                     out.radiusTopRight = r;
                     out.radiusBottomLeft = r;
                     out.radiusBottomRight = r;
                   } else {
                     warnWrongType(tbl, "radius", parentPath, diag, "an integer");
                   }
                 },
                 [](toml::table& tbl, const BarConfig& in) {
                   tbl.insert_or_assign("radius", static_cast<std::int64_t>(in.radius));
                 }
      ).constrained(constraintOf(std::optional(kBarRadiusRange)));
    }

    const Schema<BarEmptySpaceConfig>& barEmptySpaceSchema() {
      static const Schema<BarEmptySpaceConfig> s = {
          field(&BarEmptySpaceConfig::actions, "actions"),
          field(&BarEmptySpaceConfig::clickThrough, "click_through"),
      };
      return s;
    }

    const Schema<BarEmptySpaceOverride>& barEmptySpaceOverrideSchema() {
      static const Schema<BarEmptySpaceOverride> s = {
          field(&BarEmptySpaceOverride::actions, "actions"),
          optionalBoolField(&BarEmptySpaceOverride::clickThrough, "click_through"),
      };
      return s;
    }
  } // namespace

  const Schema<BarConfig>& barFieldsSchema() {
    static const Schema<BarConfig> background = {
        field(&BarConfig::widgetBackgroundThickness, "thickness", kBarWidgetBackgroundThicknessRange),
        field(&BarConfig::widgetBackgroundEnabled, ipc::group::enabled),
        colorField(&BarConfig::widgetBackgroundColor, ipc::group::color),
        optionalColorField(&BarConfig::widgetBackgroundForeground, ipc::group::foreground),
        field(&BarConfig::widgetBackgroundPadding, ipc::group::padding, kBarWidgetBackgroundPaddingRange),
        optionalDoubleField(&BarConfig::widgetBackgroundRadius, ipc::group::radius, kBarWidgetBackgroundRadiusRangeD),
        field(&BarConfig::widgetBackgroundOpacity, ipc::group::opacity, kUnitRange),
        backgroundBorderField(
            &BarConfig::widgetBackgroundBorderColor, &BarConfig::widgetBackgroundBorderSpecified,
            ipc::group::borderColor
        ),
        field(&BarConfig::widgetBackgroundBorderWidth, ipc::group::borderWidth, kBarWidgetBackgroundBorderWidthRange),
    };
    static const Schema<BarConfig> s = {
        field(&BarConfig::enabled, "enabled"),
        enumField(&BarConfig::autoHide, ipc::kAutoHide, kBarAutoHideModes),
        field(&BarConfig::autoHideDelayMs, "auto_hide_delay_ms", kBarAutoHideDelayMsRange),
        field(&BarConfig::showOnWorkspaceSwitch, "show_on_workspace_switch"),
        field(&BarConfig::reserveSpace, "reserve_space"),
        field(&BarConfig::autoHideReserveSpace, "auto_hide_reserve_space"),
        barLayerField(),
        field(&BarConfig::thickness, "thickness", kBarThicknessRange),
        field(&BarConfig::fitContent, ipc::kFitContent),
        barRadiusField(),
        field(&BarConfig::radiusTopLeft, "radius_top_left", kBarRadiusRange),
        field(&BarConfig::radiusTopRight, "radius_top_right", kBarRadiusRange),
        field(&BarConfig::radiusBottomLeft, "radius_bottom_left", kBarRadiusRange),
        field(&BarConfig::radiusBottomRight, "radius_bottom_right", kBarRadiusRange),
        field(&BarConfig::concaveEdgeCorners, "concave_edge_corners"),
        field(&BarConfig::marginEnds, "margin_ends", kBarMarginEndsRange),
        field(&BarConfig::marginEdge, "margin_edge", kBarMarginRange),
        field(&BarConfig::marginOppositeEdge, "margin_opposite_edge"),
        field(&BarConfig::padding, "padding", kBarPaddingRange),
        field(&BarConfig::widgetSpacing, "widget_spacing", kBarWidgetSpacingRange),
        field(&BarConfig::scale, "scale", kBarScaleRange),
        subTable(&BarConfig::font, "font", barFontSchema()),
        field(&BarConfig::startWidgets, "start"),
        field(&BarConfig::centerWidgets, "center"),
        field(&BarConfig::endWidgets, "end"),
        subTable("widget_background", background),
        optionalColorField(&BarConfig::widgetColor, "color"),
        optionalColorField(&BarConfig::widgetIconColor, "icon_color"),
        arrayOf<BarConfig, BarGroup>(
            &BarConfig::groups, ipc::group::groups, barGroupSchema(), [](const BarGroup& g) { return !g.id.empty(); }
        ),
        field(&BarConfig::hoverHighlight, "hover_highlight"),
        field(&BarConfig::showTooltip, "show_tooltip"),
        subTable(&BarConfig::emptySpace, ipc::kEmptySpace, barEmptySpaceSchema()),
        field(&BarConfig::actions, "actions"),
    };
    return s;
  }

  const Schema<BarMonitorOverride>& barMonitorOverrideSchema() {
    static const Schema<BarMonitorOverride> background = {
        optionalFloatField(
            &BarMonitorOverride::widgetBackgroundThickness, "thickness", kBarWidgetBackgroundThicknessRange
        ),
        optionalBoolField(&BarMonitorOverride::widgetBackgroundEnabled, ipc::group::enabled),
        optionalColorField(&BarMonitorOverride::widgetBackgroundColor, ipc::group::color),
        optionalColorField(&BarMonitorOverride::widgetBackgroundForeground, ipc::group::foreground),
        optionalDoubleField(
            &BarMonitorOverride::widgetBackgroundPadding, ipc::group::padding, kBarWidgetBackgroundPaddingRangeD
        ),
        optionalDoubleField(
            &BarMonitorOverride::widgetBackgroundRadius, ipc::group::radius, kBarWidgetBackgroundRadiusRangeD
        ),
        optionalDoubleField(
            &BarMonitorOverride::widgetBackgroundOpacity, ipc::group::opacity, kBarWidgetBackgroundOpacityRangeD
        ),
        backgroundBorderField(
            &BarMonitorOverride::widgetBackgroundBorderColor, &BarMonitorOverride::widgetBackgroundBorderSpecified,
            ipc::group::borderColor
        ),
        optionalFloatField(
            &BarMonitorOverride::widgetBackgroundBorderWidth, ipc::group::borderWidth,
            kBarWidgetBackgroundBorderWidthRange
        ),
    };
    static const Schema<BarMonitorOverride> s = {
        field(&BarMonitorOverride::match, "match"),
        field(&BarMonitorOverride::position, "position"),
        optionalBoolField(&BarMonitorOverride::enabled, "enabled"),
        optionalEnumField(&BarMonitorOverride::autoHide, ipc::kAutoHide, kBarAutoHideModes),
        optionalIntField(&BarMonitorOverride::autoHideDelayMs, "auto_hide_delay_ms", kBarAutoHideDelayMsRange),
        optionalBoolField(&BarMonitorOverride::showOnWorkspaceSwitch, "show_on_workspace_switch"),
        optionalBoolField(&BarMonitorOverride::reserveSpace, "reserve_space"),
        optionalBoolField(&BarMonitorOverride::autoHideReserveSpace, "auto_hide_reserve_space"),
        // Bar layer accepts top|overlay|auto; anything else warns and leaves it unset.
        custom<BarMonitorOverride>(
            "layer",
            [](const toml::table& tbl, BarMonitorOverride& out, std::string_view parentPath, Diagnostics& diag) {
              if (auto v = tbl["layer"].value<std::string>()) {
                if (*v == "top" || *v == "overlay" || *v == "auto") {
                  out.layer = *v;
                } else {
                  diag.warn(joinPath(parentPath, "layer"), "expected top, overlay, or auto, got \"" + *v + "\"");
                }
              } else {
                warnWrongType(tbl, "layer", parentPath, diag, "a string");
              }
            },
            [](toml::table& tbl, const BarMonitorOverride& in) {
              if (in.layer.has_value()) {
                tbl.insert_or_assign("layer", *in.layer);
              }
            }
        ),
        optionalIntField(&BarMonitorOverride::thickness, "thickness", kBarThicknessRange),
        optionalBoolField(&BarMonitorOverride::fitContent, ipc::kFitContent),
        optionalIntField(&BarMonitorOverride::radius, "radius", kBarRadiusRange),
        optionalIntField(&BarMonitorOverride::radiusTopLeft, "radius_top_left", kBarRadiusRange),
        optionalIntField(&BarMonitorOverride::radiusTopRight, "radius_top_right", kBarRadiusRange),
        optionalIntField(&BarMonitorOverride::radiusBottomLeft, "radius_bottom_left", kBarRadiusRange),
        optionalIntField(&BarMonitorOverride::radiusBottomRight, "radius_bottom_right", kBarRadiusRange),
        optionalBoolField(&BarMonitorOverride::concaveEdgeCorners, "concave_edge_corners"),
        field(&BarMonitorOverride::marginEnds, "margin_ends", kBarMarginEndsRange),
        optionalIntField(&BarMonitorOverride::marginEdge, "margin_edge", kBarMarginRange),
        optionalIntField(&BarMonitorOverride::marginOppositeEdge, "margin_opposite_edge"),
        optionalIntField(&BarMonitorOverride::padding, "padding", kBarPaddingRange),
        optionalIntField(&BarMonitorOverride::widgetSpacing, "widget_spacing", kBarWidgetSpacingRange),
        optionalFloatField(&BarMonitorOverride::scale, "scale", kBarScaleRange),
        subTable(&BarMonitorOverride::font, "font", barFontOverrideSchema()),
        optionalStringVectorField(&BarMonitorOverride::startWidgets, "start"),
        optionalStringVectorField(&BarMonitorOverride::centerWidgets, "center"),
        optionalStringVectorField(&BarMonitorOverride::endWidgets, "end"),
        subTable("widget_background", background),
        optionalColorField(&BarMonitorOverride::widgetColor, "color"),
        optionalColorField(&BarMonitorOverride::widgetIconColor, "icon_color"),
        optionalBoolField(&BarMonitorOverride::hoverHighlight, "hover_highlight"),
        optionalBoolField(&BarMonitorOverride::showTooltip, "show_tooltip"),
        arrayOf<BarMonitorOverride, BarGroup>(
            &BarMonitorOverride::groups, ipc::group::groups, barGroupSchema(),
            [](const BarGroup& g) { return !g.id.empty(); }
        ),
        subTable(&BarMonitorOverride::emptySpace, ipc::kEmptySpace, barEmptySpaceOverrideSchema()),
    };
    return s;
  }

} // namespace pollen::desktop::config::schema
