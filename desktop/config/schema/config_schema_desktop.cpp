#include "config/config_types.h"
#include "config/schema/config_schema.h"
#include "config/schema/config_schema_fields.h"
#include "config/schema/diagnostics.h"
#include "config/schema/engine.h"
#include "config/schema/ranges.h"
#include "config/widget_config.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_set>

namespace pollen::desktop::config::schema {

  const Schema<BackdropConfig>& backdropSchema() {
    static const Schema<BackdropConfig> s = {
        field(&BackdropConfig::enabled, "enabled"),
        field(&BackdropConfig::tintIntensity, "tint_intensity", kUnitRange),
    };
    return s;
  }

  const Schema<LockscreenConfig>& lockscreenSchema() {
    static const Schema<LockscreenConfig> s = {
        field(&LockscreenConfig::lockBeforeSuspend, "lock_before_suspend"),
    };
    return s;
  }

  const Schema<DesktopIconsConfig>& desktopIconsSchema() {
    static const Schema<DesktopIconsConfig> s = {
        field(&DesktopIconsConfig::enabled, "enabled"), enumField(&DesktopIconsConfig::size, "size", kDesktopIconSizes),
        field(&DesktopIconsConfig::output, "output"),   field(&DesktopIconsConfig::insertHint, "insert_hint"),
        field(&DesktopIconsConfig::locked, "locked"),
    };
    return s;
  }

  bool validDesktopWidgetName(std::string_view name) {
    return name.find_first_not_of(' ') != std::string_view::npos
        && std::ranges::none_of(name, [](unsigned char c) { return c == '.' || c < 32 || c == 127; });
  }

  namespace {
    using Widget = DesktopWidgetState;

    template <typename T> Field<T> desktopBool(bool T::* member, std::string_view key) {
      return custom<T>(
          key,
          [member, key](const toml::table& tbl, T& out, std::string_view path, Diagnostics& diag) {
            if (const auto* value = tbl[key].as_boolean()) {
              out.*member = value->get();
            } else if (tbl.contains(key)) {
              diag.error(joinPath(path, key), "expected a boolean");
            }
          },
          [member, key](toml::table& tbl, const T& in) { tbl.insert_or_assign(key, in.*member); }
      );
    }

    Field<Widget> placementNumber(float Widget::* member, std::string_view key, bool nonnegative = false) {
      return custom<Widget>(
          key,
          [member, key, nonnegative](const toml::table& tbl, Widget& widget, std::string_view path, Diagnostics& diag) {
            if (!tbl.contains(key)) {
              return;
            }
            const auto value = finiteDouble(tbl[key]);
            if (!tbl[key].is_number()
                || !value
                || std::abs(*value) > std::numeric_limits<float>::max()
                || (nonnegative && *value < 0)) {
              diag.error(
                  joinPath(path, key), nonnegative ? "expected a nonnegative finite size" : "expected a finite number"
              );
              return;
            }
            widget.*member = static_cast<float>(*value);
          },
          [member, key](toml::table& tbl, const Widget& widget) {
            tbl.insert_or_assign(key, static_cast<double>(widget.*member));
          }
      );
    }

    void readSettings(const toml::table& tbl, Widget& widget, std::string_view path, Diagnostics& diag) {
      const auto* settings = tbl["settings"].as_table();
      if (!settings) {
        warnWrongType(tbl, "settings", path, diag, "a table");
        return;
      }
      forEachWidgetSetting(
          *settings,
          [&](std::string key, const toml::node& node) {
            auto value = readWidgetSettingValue(node);
            if (!value
                || (node.is_floating_point() && !std::isfinite(node.as_floating_point()->get()))
                || (node.is_array() && node.as_array()->size() != std::get<std::vector<std::string>>(*value).size())) {
              diag.error(joinPath(joinPath(path, "settings"), key), "invalid widget setting value");
              return;
            }
            widget.settings.emplace(std::move(key), std::move(*value));
          },
          !widget.type.contains('/')
      );
    }

    void writeSettings(toml::table& tbl, const Widget& widget) {
      if (widget.settings.empty()) {
        return;
      }
      toml::table settings;
      const auto insert = widget.type.contains('/') ? insertSettingValue : insertWidgetSetting;
      for (const auto& [key, value] : widget.settings) {
        insert(settings, key, value);
      }
      tbl.insert_or_assign("settings", std::move(settings));
    }

    const Schema<Widget>& desktopWidgetSchema() {
      static const Schema<Widget> fields = {
          field(&Widget::type, "type"),
          field(&Widget::outputName, "output"),
          enumField(&Widget::anchor, "anchor", kDesktopWidgetAnchors),
          placementNumber(&Widget::offsetX, "offset_x"),
          placementNumber(&Widget::offsetY, "offset_y"),
          placementNumber(&Widget::boxWidth, "box_width", true),
          placementNumber(&Widget::boxHeight, "box_height", true),
          placementNumber(&Widget::rotationRad, "rotation"),
          desktopBool(&Widget::flipX, "flip_x"),
          desktopBool(&Widget::flipY, "flip_y"),
          desktopBool(&Widget::enabled, "enabled"),
          custom<Widget>("settings", readSettings, writeSettings),
      };
      return fields;
    }

    bool validOutput(std::string_view name) {
      return !StringUtils::trimView(name).empty()
          && std::ranges::none_of(name, [](unsigned char c) { return c < 32 || c == 127; });
    }

    using Canvas = DesktopWidgetCanvas;

    Field<Canvas> dimension(int Canvas::* member, std::string_view key) {
      return custom<Canvas>(
          key,
          [member, key](const toml::table& tbl, Canvas& canvas, std::string_view path, Diagnostics& diag) {
            const auto* value = tbl[key].as_integer();
            if (!value || value->get() <= 0 || value->get() > std::numeric_limits<int>::max()) {
              diag.componentError(joinPath(path, key), std::string(path), "expected a positive integer");
              return;
            }
            canvas.*member = static_cast<int>(value->get());
          },
          [member, key](toml::table& tbl, const Canvas& canvas) { tbl.insert_or_assign(key, canvas.*member); }
      );
    }

    const Schema<Canvas>& canvasSchema() {
      static const Schema<Canvas> fields = {dimension(&Canvas::width, "width"), dimension(&Canvas::height, "height")};
      return fields;
    }

    void
    readProfile(const toml::table& profile, DesktopWidgetProfile& out, const std::string& path, Diagnostics& diag) {
      out.canvases.clear();
      if (const auto* canvases = profile["canvas"].as_table()) {
        std::unordered_set<std::string> bindings;
        for (const auto& [name, node] : *canvases) {
          const auto owner = joinPath(path + ".canvas", name.str());
          if (!validOutput(name.str()) || !bindings.insert(StringUtils::toLower(name.str())).second) {
            diag.error(owner, "expected a unique output descriptor or connector name");
          } else if (const auto* table = node.as_table()) {
            Canvas canvas;
            readInto(*table, canvas, canvasSchema(), owner, diag);
            if (canvas.width && canvas.height) {
              out.canvases.emplace(name.str(), canvas);
            }
          } else {
            diag.componentError(owner, owner, "expected a table");
          }
        }
      } else if (profile.contains("canvas")) {
        diag.error(path + ".canvas", "expected a table");
      }

      auto& widgets = out.widgets;
      const auto* entries = profile["widget"].as_table();
      if (!entries && profile.contains("widget")) {
        diag.error(path + ".widget", "expected a table");
        return;
      }
      const auto append = [&](std::string_view id, const toml::node& node) {
        const auto owner = joinPath(path + ".widget", id);
        if (!validDesktopWidgetName(id)) {
          diag.error(owner, "expected a nonempty widget id without dots or control characters");
          return;
        }
        auto& widget = widgets.emplace_back();
        widget.id = id;
        const auto* table = node.as_table();
        if (!table) {
          diag.componentError(owner, owner, "expected a table");
          return;
        }
        Diagnostics fields;
        readInto(*table, widget, desktopWidgetSchema(), owner, fields);
        for (auto& entry : fields.entries) {
          diag.componentError(std::move(entry.path), owner, std::move(entry.message));
        }
        if (StringUtils::trim(widget.type).empty()) {
          diag.componentError(owner + ".type", owner, "expected a nonempty widget type");
        }
        if (!validOutput(widget.outputName)) {
          diag.componentError(owner + ".output", owner, "expected an output descriptor or connector name");
        }
      };

      widgets.clear();
      widgets.reserve(entries ? entries->size() : 0);
      std::unordered_set<std::string_view> ordered;
      if (const auto* order = profile["widget_order"].as_array()) {
        for (std::size_t i = 0; i < order->size(); ++i) {
          const auto id = (*order)[i].value<std::string_view>();
          if (!id || !entries || !entries->contains(*id) || !ordered.insert(*id).second) {
            diag.error(
                path + ".widget_order[" + std::to_string(i) + "]", "expected a unique id of a widget in this profile"
            );
            continue;
          }
          append(*id, *entries->get(*id));
        }
      } else if (profile.contains("widget_order")) {
        diag.error(path + ".widget_order", "expected an array of widget ids");
      }
      // An older order override must never hide later file additions (desktop_widgets_config_test).
      if (entries) {
        for (const auto& [id, node] : *entries) {
          if (!ordered.contains(id.str())) {
            append(id.str(), node);
          }
        }
      }
    }

    void readProfiles(const toml::table& tbl, DesktopWidgetsConfig& out, std::string_view path, Diagnostics& diag) {
      if (const auto* profiles = tbl["profile"].as_table()) {
        for (const auto& [name, node] : *profiles) {
          const auto base = joinPath(joinPath(path, "profile"), name.str());
          if (!validDesktopWidgetName(name.str())) {
            diag.error(base, "expected a nonempty profile name without dots or control characters");
          } else if (const auto* profile = node.as_table()) {
            readProfile(*profile, out.profiles[std::string(name.str())], base, diag);
          } else {
            diag.error(base, "expected a table");
          }
        }
      } else if (tbl.contains("profile")) {
        diag.error(joinPath(path, "profile"), "expected a table");
      }
    }

    void writeProfiles(toml::table& tbl, const DesktopWidgetsConfig& in) {
      toml::table profiles;
      for (const auto& [name, layout] : in.profiles) {
        toml::array order;
        toml::table entries;
        for (const auto& widget : layout.widgets) {
          order.push_back(widget.id);
          entries.insert_or_assign(widget.id, writeTable(widget, desktopWidgetSchema()));
        }
        toml::table profile;
        profile.insert("widget_order", std::move(order));
        if (!layout.canvases.empty()) {
          toml::table canvases;
          for (const auto& [output, canvas] : layout.canvases) {
            canvases.insert(output, writeTable(canvas, canvasSchema()));
          }
          profile.insert("canvas", std::move(canvases));
        }
        if (!entries.empty()) {
          profile.insert("widget", std::move(entries));
        }
        profiles.insert(name, std::move(profile));
      }
      tbl.insert_or_assign("profile", std::move(profiles));
    }

    void findUnknownProfileKeys(const toml::table& tbl, std::string_view path, std::vector<std::string>& unknown) {
      const auto* profiles = tbl["profile"].as_table();
      if (!profiles) {
        return;
      }
      for (const auto& [name, node] : *profiles) {
        const auto* profile = node.as_table();
        if (!profile) {
          continue;
        }
        const auto base = joinPath(joinPath(path, "profile"), name.str());
        for (const auto& [key, value] : *profile) {
          if (key == "widget" && value.is_table()) {
            for (const auto& [id, widget] : *value.as_table()) {
              if (const auto* entry = widget.as_table()) {
                collectUnknownKeys(*entry, desktopWidgetSchema(), joinPath(base + ".widget", id.str()), unknown);
              }
            }
          } else if (key == "canvas" && value.is_table()) {
            for (const auto& [output, canvas] : *value.as_table()) {
              if (const auto* entry = canvas.as_table()) {
                collectUnknownKeys(*entry, canvasSchema(), joinPath(base + ".canvas", output.str()), unknown);
              }
            }
          } else if (key != "widget_order" && key != "widget" && key != "canvas") {
            unknown.push_back(joinPath(base, key.str()));
          }
        }
      }
    }

    const Schema<DesktopWidgetsGridState>& desktopWidgetsGridSchema() {
      static const Schema<DesktopWidgetsGridState> s = {
          desktopBool(&DesktopWidgetsGridState::visible, "visible"),
          field(&DesktopWidgetsGridState::cellSize, "cell_size", Range<std::int64_t>{8, 256}),
          field(&DesktopWidgetsGridState::majorInterval, "major_interval", Range<std::int64_t>{1, 16}),
      };
      return s;
    }
  } // namespace

  const Schema<DesktopWidgetsConfig>& desktopWidgetsSchema() {
    static const Schema<DesktopWidgetsConfig> s = {
        desktopBool(&DesktopWidgetsConfig::enabled, "enabled"),
        subTable(&DesktopWidgetsConfig::grid, "grid", desktopWidgetsGridSchema()),
        {"profile", readProfiles, writeProfiles, findUnknownProfileKeys},
        custom<DesktopWidgetsConfig>(
            "active_profile",
            [](const toml::table& tbl, DesktopWidgetsConfig& out, std::string_view path, Diagnostics& diag) {
              if (tbl.contains("active_profile")) {
                const auto name = tbl["active_profile"].value<std::string_view>();
                if (name && out.profiles.contains(*name)) {
                  out.activeProfile = *name;
                } else {
                  diag.error(
                      joinPath(path, "active_profile"), "expected the name of an existing desktop widget profile"
                  );
                }
              }
            },
            [](toml::table& tbl, const DesktopWidgetsConfig& in) {
              tbl.insert_or_assign("active_profile", in.activeProfile);
            }
        ),
    };
    return s;
  }

  namespace {
    const Schema<WallpaperAutomationConfig>& wallpaperAutomationSchema() {
      static const Schema<WallpaperAutomationConfig> s = {
          field(&WallpaperAutomationConfig::enabled, "enabled"),
          field(&WallpaperAutomationConfig::intervalSeconds, "interval_seconds", kWallpaperAutomationIntervalRange),
          // order accepts case-insensitive random|alphabetical.
          custom<WallpaperAutomationConfig>(
              "order",
              [](const toml::table& tbl, WallpaperAutomationConfig& out, std::string_view parentPath,
                 Diagnostics& diag) {
                if (auto v = tbl["order"].value<std::string>()) {
                  const std::string lowered = StringUtils::toLower(StringUtils::trim(*v));
                  if (auto parsed = enumFromKey(kWallpaperAutomationOrders, lowered)) {
                    out.order = *parsed;
                  } else {
                    diag.warn(joinPath(parentPath, "order"), "expected random|alphabetical, got \"" + *v + "\"");
                  }
                } else {
                  warnWrongType(
                      tbl, "order", parentPath, diag,
                      enumKeyList(kWallpaperAutomationOrders, std::size(kWallpaperAutomationOrders))
                  );
                }
              },
              [](toml::table& tbl, const WallpaperAutomationConfig& in) {
                tbl.insert_or_assign("order", std::string(enumToKey(kWallpaperAutomationOrders, in.order)));
              }
          ).constrained(constraintOf(kWallpaperAutomationOrders, std::size(kWallpaperAutomationOrders))),
          field(&WallpaperAutomationConfig::recursive, "recursive"),
          field(&WallpaperAutomationConfig::pauseOnFullscreen, "pause_on_fullscreen"),
      };
      return s;
    }

    const Schema<WallpaperMonitorOverride>& wallpaperMonitorSchema() {
      static const Schema<WallpaperMonitorOverride> s = {
          field(&WallpaperMonitorOverride::match, "match"),
          optionalBoolField(&WallpaperMonitorOverride::enabled, "enabled"),
          colorSpecField(&WallpaperMonitorOverride::fillColor, "fill_color", /*alwaysEmit=*/false),
          optionalPathStringField(&WallpaperMonitorOverride::directory, "directory"),
          optionalPathStringField(&WallpaperMonitorOverride::directoryLight, "directory_light"),
          optionalPathStringField(&WallpaperMonitorOverride::directoryDark, "directory_dark"),
      };
      return s;
    }
  } // namespace

  const Schema<WallpaperConfig>& wallpaperSchema() {
    static const Schema<WallpaperConfig> s = {
        field(&WallpaperConfig::enabled, "enabled"),
        enumField(&WallpaperConfig::fillMode, "fill_mode", kWallpaperFillModes),
        colorSpecField(&WallpaperConfig::fillColor, "fill_color", /*alwaysEmit=*/true),
        enumArrayField(
            &WallpaperConfig::transitions, "transition", kWallpaperTransitions, std::optional<WallpaperTransition>{}
        ),
        field(&WallpaperConfig::transitionDurationMs, "transition_duration", kWallpaperTransitionDurationRange),
        field(&WallpaperConfig::edgeSmoothness, "edge_smoothness", kUnitRange),
        field(&WallpaperConfig::transitionOnStartup, "transition_on_startup"),
        field(&WallpaperConfig::syncTransitions, "sync_transitions"),
        pathStringField(&WallpaperConfig::directory, "directory"),
        pathStringField(&WallpaperConfig::directoryLight, "directory_light"),
        pathStringField(&WallpaperConfig::directoryDark, "directory_dark"),
        field(&WallpaperConfig::perMonitorDirectories, "per_monitor_directories"),
        subTable(&WallpaperConfig::automation, "automation", wallpaperAutomationSchema()),
        namedMap<WallpaperConfig, WallpaperMonitorOverride>(
            &WallpaperConfig::monitorOverrides, "monitor", wallpaperMonitorSchema(),
            [](WallpaperMonitorOverride& o, std::string_view name) { o.match = std::string(name); },
            [](const WallpaperMonitorOverride& o) { return o.match; }
        ),
    };
    return s;
  }

} // namespace pollen::desktop::config::schema
