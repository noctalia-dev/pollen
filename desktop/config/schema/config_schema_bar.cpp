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
    constexpr Range<std::int64_t> kBarThicknessRange{10, 300};
    constexpr Range<float> kBarCapsuleThicknessRange{0.1F, 1.0F};
    constexpr Range<float> kBarScaleRange{0.5F, 4.0F};
    constexpr Range<float> kBarCapsulePaddingRange{0.0F, 48.0F};
    constexpr Range<float> kBarCapsuleRadiusRangeF{0.0F, 80.0F};
    constexpr Range<double> kBarCapsulePaddingRangeD{0.0, 48.0};
    constexpr Range<double> kBarCapsuleRadiusRangeD{0.0, 80.0};
    constexpr Range<double> kBarCapsuleOpacityRangeD{0.0, 1.0};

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

    // The capsule_border pair: a bool "specified" flag plus an optional<ColorSpec>.
    // A present key (even empty) sets specified=true; an empty value means "no
    // outline" (nullopt). Emitted only when specified, as the color or empty string.
    template <typename Struct>
    Field<Struct> capsuleBorderField(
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

    const Schema<BarCapsuleGroupStyle>& barCapsuleGroupSchema() {
      static const Schema<BarCapsuleGroupStyle> s = {
          // id is trimmed; empty-id rows are dropped by the consuming keep predicate.
          custom<BarCapsuleGroupStyle>(
              ipc::capsule::id,
              [](const toml::table& tbl, BarCapsuleGroupStyle& out, std::string_view parentPath, Diagnostics& diag) {
                if (auto v = tbl[ipc::capsule::id].value<std::string>()) {
                  out.id = StringUtils::trim(*v);
                } else {
                  warnWrongType(tbl, ipc::capsule::id, parentPath, diag, "a string");
                }
              },
              [](toml::table& tbl, const BarCapsuleGroupStyle& in) { tbl.insert_or_assign(ipc::capsule::id, in.id); }
          ),
          field(&BarCapsuleGroupStyle::enabled, ipc::capsule::enabled),
          field(&BarCapsuleGroupStyle::members, ipc::capsule::members),
          colorField(&BarCapsuleGroupStyle::fill, ipc::capsule::fill),
          capsuleBorderField(
              &BarCapsuleGroupStyle::border, &BarCapsuleGroupStyle::borderSpecified, ipc::capsule::border
          ),
          field(&BarCapsuleGroupStyle::borderWidth, ipc::capsule::borderWidth, kBarCapsuleBorderWidthRange),
          optionalColorField(&BarCapsuleGroupStyle::foreground, ipc::capsule::foreground),
          field(&BarCapsuleGroupStyle::padding, ipc::capsule::padding, kBarCapsulePaddingRange),
          optionalFloatField(&BarCapsuleGroupStyle::radius, ipc::capsule::radius, kBarCapsuleRadiusRangeF),
          field(&BarCapsuleGroupStyle::opacity, ipc::capsule::opacity, kUnitRange),
          field(&BarCapsuleGroupStyle::accordion, ipc::capsule::accordion),
          enumField(&BarCapsuleGroupStyle::accordionDirection, ipc::capsule::direction, kBarAccordionDirections),
          optionalIntField(
              &BarCapsuleGroupStyle::accordionDurationMs, ipc::capsule::duration, kBarCapsuleAccordionMsRange
          ),
          optionalIntField(&BarCapsuleGroupStyle::accordionDelayMs, ipc::capsule::delay, kBarCapsuleAccordionMsRange),
          optionalIntField(&BarCapsuleGroupStyle::widgetSpacing, ipc::capsule::spacing),
      };
      return s;
    }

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
      );
    }

    // radius seeds all four corners; per-corner keys below override it.
    Field<BarConfig> barRadiusField() {
      return custom<BarConfig>(
          "radius",
          [](const toml::table& tbl, BarConfig& out, std::string_view parentPath, Diagnostics& diag) {
            if (auto v = tbl["radius"].value<std::int64_t>()) {
              const auto r = static_cast<std::int32_t>(applyRange(*v, kShellRadiusRange));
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
      );
    }

    const Schema<BarDeadZoneConfig>& barDeadZoneSchema() {
      static const Schema<BarDeadZoneConfig> s = {
          field(&BarDeadZoneConfig::actions, "actions"),
          field(&BarDeadZoneConfig::clickThrough, "click_through"),
      };
      return s;
    }

    const Schema<BarDeadZoneOverride>& barDeadZoneOverrideSchema() {
      static const Schema<BarDeadZoneOverride> s = {
          field(&BarDeadZoneOverride::actions, "actions"),
          optionalBoolField(&BarDeadZoneOverride::clickThrough, "click_through"),
      };
      return s;
    }
  } // namespace

  const Schema<BarConfig>& barFieldsSchema() {
    static const Schema<BarConfig> s = {
        field(&BarConfig::enabled, "enabled"),
        field(&BarConfig::autoHide, ipc::kAutoHide),
        field(&BarConfig::autoHideDelayMs, "auto_hide_delay_ms", kBarAutoHideDelayMsRange),
        field(&BarConfig::smartAutoHide, ipc::kSmartAutoHide),
        field(&BarConfig::showOnWorkspaceSwitch, "show_on_workspace_switch"),
        field(&BarConfig::reserveSpace, "reserve_space"),
        field(&BarConfig::autoHideReserveSpace, "auto_hide_reserve_space"),
        barLayerField(),
        field(&BarConfig::thickness, "thickness", kBarThicknessRange),
        field(&BarConfig::fitContent, ipc::kFitContent),
        barRadiusField(),
        field(&BarConfig::radiusTopLeft, "radius_top_left", kShellRadiusRange),
        field(&BarConfig::radiusTopRight, "radius_top_right", kShellRadiusRange),
        field(&BarConfig::radiusBottomLeft, "radius_bottom_left", kShellRadiusRange),
        field(&BarConfig::radiusBottomRight, "radius_bottom_right", kShellRadiusRange),
        field(&BarConfig::concaveEdgeCorners, "concave_edge_corners"),
        field(&BarConfig::marginEnds, "margin_ends", kBarMarginEndsPercentRange),
        field(&BarConfig::marginEdge, "margin_edge"),
        field(&BarConfig::marginOppositeEdge, "margin_opposite_edge"),
        field(&BarConfig::padding, "padding"),
        field(&BarConfig::widgetSpacing, "widget_spacing"),
        field(&BarConfig::capsuleThickness, "capsule_thickness", kBarCapsuleThicknessRange),
        field(&BarConfig::scale, "scale", kBarScaleRange),
        subTable(&BarConfig::font, "font", barFontSchema()),
        field(&BarConfig::startWidgets, "start"),
        field(&BarConfig::centerWidgets, "center"),
        field(&BarConfig::endWidgets, "end"),
        field(&BarConfig::widgetCapsuleDefault, "capsule"),
        colorField(&BarConfig::widgetCapsuleFill, "capsule_fill"),
        optionalColorField(&BarConfig::widgetCapsuleForeground, "capsule_foreground"),
        optionalColorField(&BarConfig::widgetColor, "color"),
        optionalColorField(&BarConfig::widgetIconColor, "icon_color"),
        arrayOf<BarConfig, BarCapsuleGroupStyle>(
            &BarConfig::widgetCapsuleGroups, ipc::capsule::groups, barCapsuleGroupSchema(),
            [](const BarCapsuleGroupStyle& g) { return !g.id.empty(); }
        ),
        field(&BarConfig::widgetCapsulePadding, "capsule_padding", kBarCapsulePaddingRange),
        optionalDoubleField(&BarConfig::widgetCapsuleRadius, "capsule_radius", kBarCapsuleRadiusRangeD),
        field(&BarConfig::widgetCapsuleOpacity, "capsule_opacity", kUnitRange),
        capsuleBorderField(&BarConfig::widgetCapsuleBorder, &BarConfig::widgetCapsuleBorderSpecified, "capsule_border"),
        field(&BarConfig::widgetCapsuleBorderWidth, "capsule_border_width", kBarCapsuleBorderWidthRange),
        field(&BarConfig::hoverHighlight, "hover_highlight"),
        field(&BarConfig::showTooltip, "show_tooltip"),
        subTable(&BarConfig::deadZone, "dead_zone", barDeadZoneSchema()),
        field(&BarConfig::actions, "actions"),
    };
    return s;
  }

  const Schema<BarMonitorOverride>& barMonitorOverrideSchema() {
    static const Schema<BarMonitorOverride> s = {
        field(&BarMonitorOverride::match, "match"),
        field(&BarMonitorOverride::position, "position"),
        optionalBoolField(&BarMonitorOverride::enabled, "enabled"),
        optionalBoolField(&BarMonitorOverride::autoHide, ipc::kAutoHide),
        optionalIntField(&BarMonitorOverride::autoHideDelayMs, "auto_hide_delay_ms", kBarAutoHideDelayMsRange),
        optionalBoolField(&BarMonitorOverride::smartAutoHide, ipc::kSmartAutoHide),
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
        optionalIntField(&BarMonitorOverride::radius, "radius", kShellRadiusRange),
        optionalIntField(&BarMonitorOverride::radiusTopLeft, "radius_top_left", kShellRadiusRange),
        optionalIntField(&BarMonitorOverride::radiusTopRight, "radius_top_right", kShellRadiusRange),
        optionalIntField(&BarMonitorOverride::radiusBottomLeft, "radius_bottom_left", kShellRadiusRange),
        optionalIntField(&BarMonitorOverride::radiusBottomRight, "radius_bottom_right", kShellRadiusRange),
        optionalBoolField(&BarMonitorOverride::concaveEdgeCorners, "concave_edge_corners"),
        field(&BarMonitorOverride::marginEnds, "margin_ends", kBarMarginEndsPercentRange),
        optionalIntField(&BarMonitorOverride::marginEdge, "margin_edge"),
        optionalIntField(&BarMonitorOverride::marginOppositeEdge, "margin_opposite_edge"),
        optionalIntField(&BarMonitorOverride::padding, "padding"),
        optionalIntField(&BarMonitorOverride::widgetSpacing, "widget_spacing"),
        optionalFloatField(&BarMonitorOverride::scale, "scale", kBarScaleRange),
        subTable(&BarMonitorOverride::font, "font", barFontOverrideSchema()),
        optionalFloatField(&BarMonitorOverride::capsuleThickness, "capsule_thickness", kBarCapsuleThicknessRange),
        optionalStringVectorField(&BarMonitorOverride::startWidgets, "start"),
        optionalStringVectorField(&BarMonitorOverride::centerWidgets, "center"),
        optionalStringVectorField(&BarMonitorOverride::endWidgets, "end"),
        optionalBoolField(&BarMonitorOverride::widgetCapsuleDefault, "capsule"),
        optionalColorField(&BarMonitorOverride::widgetCapsuleFill, "capsule_fill"),
        optionalColorField(&BarMonitorOverride::widgetCapsuleForeground, "capsule_foreground"),
        optionalColorField(&BarMonitorOverride::widgetColor, "color"),
        optionalColorField(&BarMonitorOverride::widgetIconColor, "icon_color"),
        optionalDoubleField(&BarMonitorOverride::widgetCapsulePadding, "capsule_padding", kBarCapsulePaddingRangeD),
        optionalDoubleField(&BarMonitorOverride::widgetCapsuleRadius, "capsule_radius", kBarCapsuleRadiusRangeD),
        optionalDoubleField(&BarMonitorOverride::widgetCapsuleOpacity, "capsule_opacity", kBarCapsuleOpacityRangeD),
        capsuleBorderField(
            &BarMonitorOverride::widgetCapsuleBorder, &BarMonitorOverride::widgetCapsuleBorderSpecified,
            "capsule_border"
        ),
        optionalFloatField(
            &BarMonitorOverride::widgetCapsuleBorderWidth, "capsule_border_width", kBarCapsuleBorderWidthRange
        ),
        optionalBoolField(&BarMonitorOverride::hoverHighlight, "hover_highlight"),
        optionalBoolField(&BarMonitorOverride::showTooltip, "show_tooltip"),
        // capsule_group: read-only here (overrides serialize via the resolved bar).
        custom<BarMonitorOverride>(
            ipc::capsule::groups,
            [](const toml::table& tbl, BarMonitorOverride& out, std::string_view parentPath, Diagnostics& diag) {
              const auto* arr = tbl[ipc::capsule::groups].as_array();
              if (arr == nullptr) {
                warnWrongType(tbl, ipc::capsule::groups, parentPath, diag, "an array of tables");
                return;
              }
              std::vector<BarCapsuleGroupStyle> groups;
              for (std::size_t index = 0; index < arr->size(); ++index) {
                const auto& node = (*arr)[index];
                const auto* sub = node.as_table();
                if (sub == nullptr) {
                  warnWrongType(
                      diag, joinPath(parentPath, ipc::capsule::groups) + '[' + std::to_string(index) + ']', node,
                      "a table"
                  );
                  continue;
                }
                BarCapsuleGroupStyle g{};
                readInto(*sub, g, barCapsuleGroupSchema(), joinPath(parentPath, ipc::capsule::groups), diag);
                if (!g.id.empty()) {
                  groups.push_back(std::move(g));
                }
              }
              out.widgetCapsuleGroups = std::move(groups);
            },
            [](toml::table&, const BarMonitorOverride&) {}
        ),
        subTable(&BarMonitorOverride::deadZone, "dead_zone", barDeadZoneOverrideSchema()),
    };
    return s;
  }

} // namespace pollen::desktop::config::schema
