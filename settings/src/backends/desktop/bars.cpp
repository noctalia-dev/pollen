#include "backends/desktop/bars.h"

#include "backends/config_document.h"
#include "backends/desktop/bar_value.h"
#include "pollen-desktop-ipc/bar.h"

#include <algorithm>
#include <format>

namespace pollen::desktop {
  namespace {
    std::string_view keyOf(const Setting& field) {
      return field.widget ? std::string_view(field.widgetKey)
                          : std::string_view(field.id).substr(field.id.find('.') + 1);
    }

    bool present(const Json& table, const Setting& field) {
      if (keyOf(field) == "auto_hide_mode" && field.surface()) {
        return table.contains(ipc::kAutoHide) || table.contains(ipc::kSmartAutoHide);
      }
      return !atPath(table, keyOf(field)).is_null();
    }

    std::optional<Value> readField(const Setting& field, const Json& table) {
      if (keyOf(field) == "auto_hide_mode" && field.surface()) {
        const auto& smart = lookup(table, ipc::kSmartAutoHide);
        const auto& hide = lookup(table, ipc::kAutoHide);
        if ((!smart.is_null() && !smart.is_boolean()) || (!hide.is_null() && !hide.is_boolean())) {
          return {};
        }
        return std::string(smart == true ? "Smart" : hide == true ? "On" : "Off");
      }
      return decodeBarValue(field, atPath(table, keyOf(field)));
    }

    void loadField(
        const Setting& field, const Json& effective, const Json& base, const Json& saved, Values& values,
        Values& fileValues, BarFields& fields
    ) {
      if (present(base, field)) {
        if (auto value = readField(field, base)) {
          fileValues.emplace(field.id, std::move(*value));
        }
      }
      if (present(saved, field)) {
        fields[field.id] = BarEdit::Saved;
      }
      if (present(effective, field)) {
        if (auto value = readField(field, effective)) {
          values.insert_or_assign(field.id, std::move(*value));
        } else {
          fields[field.id] = BarEdit::Unsupported;
        }
      }
    }

    namespace wire = ipc::group;

    BarGroupScope readGroups(const Json& effective, const Json& saved) {
      BarGroupScope result;
      if (saved.contains(wire::groups)) {
        result.edit = BarEdit::Saved;
      }
      const auto& rows = lookup(effective, wire::groups);
      if (!rows.is_array()) {
        return {.edit = BarEdit::Unsupported};
      }
      for (const auto& row : rows) {
        BarGroup group;
        const auto& id = lookup(row, wire::id);
        const auto& members = lookup(row, wire::members);
        if (!id.is_string()
            || id.get_ref<const std::string&>().empty()
            || (!members.is_null() && (!members.is_array() || !std::ranges::all_of(members, &Json::is_string)))) {
          return {.edit = BarEdit::Unsupported};
        }
        group.token = std::string(ipc::kGroupTokenPrefix) + id.get_ref<const std::string&>();
        if (std::ranges::contains(result.groups, group.token, &BarGroup::token)) {
          return {.edit = BarEdit::Unsupported};
        }
        if (members.is_array()) {
          group.members = members.get<StringList>();
        }
        const auto optional = []<class T>(const Json& table, const char* key, std::optional<T>& value) {
          if (table.contains(key)) {
            value = table.at(key).get<T>();
          }
        };
        try {
          group.enabled = row.value(wire::enabled, group.enabled);
          if (row.contains(wire::background)) {
            const auto& background = row.at(wire::background);
            group.backgroundEnabled = background.value(wire::enabled, group.backgroundEnabled);
            optional(background, wire::color, group.fill);
            optional(background, wire::borderWidth, group.borderWidth);
            optional(background, wire::padding, group.padding);
            optional(background, wire::opacity, group.opacity);
            optional(background, wire::foreground, group.foreground);
            optional(background, wire::borderColor, group.border);
            optional(background, wire::radius, group.radius);
          }
          group.accordion = row.value(wire::accordion, group.accordion);
          const auto direction = row.value(wire::direction, std::string(wire::end));
          if (direction != wire::start && direction != wire::end) {
            return {.edit = BarEdit::Unsupported};
          }
          group.towardStart = direction == wire::start;
          optional(row, wire::spacing, group.spacing);
          optional(row, wire::duration, group.duration);
          optional(row, wire::delay, group.delay);
        } catch (const Json::type_error&) {
          return {.edit = BarEdit::Unsupported};
        }
        result.groups.push_back(std::move(group));
      }
      return result;
    }

    Json encodeGroups(const std::vector<BarGroup>& groups) {
      auto rows = Json::array();
      for (const auto& group : groups) {
        Json row = {
            {wire::id, group.token.substr(ipc::kGroupTokenPrefix.size())},
            {wire::members, group.members},
            {wire::enabled, group.enabled},
            {wire::accordion, group.accordion},
            {wire::direction, group.towardStart ? wire::start : wire::end}
        };
        const auto optional = [](Json& table, const char* key, const auto& value) {
          if (value) {
            table[key] = *value;
          }
        };
        Json background;
        if (!group.backgroundEnabled) {
          background[wire::enabled] = false;
        }
        optional(background, wire::color, group.fill);
        optional(background, wire::borderWidth, group.borderWidth);
        optional(background, wire::padding, group.padding);
        optional(background, wire::opacity, group.opacity);
        optional(background, wire::foreground, group.foreground);
        optional(background, wire::borderColor, group.border);
        optional(background, wire::radius, group.radius);
        if (!background.empty()) {
          row[wire::background] = std::move(background);
        }
        optional(row, wire::spacing, group.spacing);
        optional(row, wire::duration, group.duration);
        optional(row, wire::delay, group.delay);
        rows.push_back(std::move(row));
      }
      return rows;
    }

    MouseActions readActions(const Json& table) {
      MouseActions actions;
      for (const auto& [key, value] : table.items()) {
        if (value.is_string()) {
          actions.emplace(key, value.get<std::string>());
        }
      }
      return actions;
    }

    WidgetActions readWidgetActions(const Json& root) {
      namespace keys = ipc::widget_actions;
      WidgetActions actions;
      const auto strings = [](const Json& list) {
        return list.is_array() && std::ranges::all_of(list, &Json::is_string) ? list.get<StringList>() : StringList{};
      };
      actions.gestures = strings(lookup(root, keys::gestures));
      for (const auto& command : lookup(root, keys::commands)) {
        const auto& verb = lookup(command, keys::verb);
        const auto& label = lookup(command, keys::label);
        const auto& description = lookup(command, keys::description);
        const auto& arguments = lookup(command, keys::arguments);
        if (verb.is_string() && label.is_string() && description.is_string() && arguments.is_string()) {
          actions.commands[verb.get<std::string>()] = {
              label, description, arguments, lookup(command, keys::required) == true
          };
        }
      }
      for (const auto& [type, info] : lookup(root, keys::types).items()) {
        actions.types[type] = {readActions(lookup(info, keys::defaults)), strings(lookup(info, keys::reserved))};
      }
      for (const auto& [name, defaults] : lookup(root, keys::instances).items()) {
        actions.instances.emplace(name, readActions(defaults));
      }
      for (const auto& [bar, monitors] : lookup(root, keys::monitors).items()) {
        for (const auto& [scope, widgets] : monitors.items()) {
          for (const auto& [name, defaults] : widgets.items()) {
            actions.monitors[bar][scope].emplace(name, readActions(defaults));
          }
        }
      }
      return actions;
    }

    void readWidget(
        BarWidget& widget, const std::string& type, const Json& table, const Json& file, const Json& saved,
        const WidgetActions& catalog
    ) {
      widget.fileActions = readActions(lookup(file, "actions"));
      const auto info = catalog.types.find(type);
      for (const auto& gesture : catalog.gestures) {
        const auto& action = lookup(lookup(saved, "actions"), gesture);
        if (action.is_string()
            && (info == catalog.types.end() || !std::ranges::contains(info->second.reserved, gesture))) {
          widget.actions.emplace(gesture, action.get<std::string>());
        }
      }
      for (const auto& field : widgetSettings()) {
        if (field.widgetType == type) {
          loadField(field, table, file, saved, widget.values, widget.fileValues, widget.fields);
        }
      }
    }

    SurfaceProfile readSurface(
        const std::string& name, const Json& effective, const Json& base, const Json& saved, const Json& baseline
    ) {
      auto bar = Model::defaultSurface(name);
      bar.sourceName = name;
      bar.fromFile = base.is_object();
      bar.actions = readActions(lookup(effective, "actions"));
      if (effective.contains(wire::groups) || saved.contains(wire::groups)) {
        bar.groups[""] = readGroups(effective, saved);
      }
      for (const auto& field : settings()) {
        if (field.surface()) {
          loadField(field, effective, baseline, saved, bar.base, bar.fileValues[""], bar.fields[""]);
        }
      }
      // The daemon exports fully resolved monitor values keyed by match. Only keys in the two
      // sparse layers are overrides, and their table name can differ from match (desktop_store_test).
      const auto& inherited = lookup(base, "monitor");
      const auto& local = lookup(saved, "monitor");
      for (const auto* layer : {&inherited, &local}) {
        for (const auto& [key, table] : layer->items()) {
          if (!table.is_object() || key.empty()) {
            continue;
          }
          const auto& file = lookup(inherited, key);
          const auto& overrides = lookup(local, key);
          const auto& match = overrides.contains("match") ? lookup(overrides, "match") : lookup(file, "match");
          const auto& scope = match.is_string() && !match.get_ref<const std::string&>().empty()
              ? match.get_ref<const std::string&>()
              : key;
          if (!bar.monitorKeys.emplace(scope, key).second) {
            continue;
          }
          if (file.is_object()) {
            bar.fileMonitors.insert(scope);
          }
          auto& values = bar.overrides[scope];
          const auto& resolved = lookup(lookup(effective, "monitor"), scope);
          if (file.contains(wire::groups) || overrides.contains(wire::groups)) {
            bar.groups[scope] = readGroups(resolved, overrides);
          }
          for (const auto& field : settings()) {
            if (field.surface() && (present(file, field) || present(overrides, field))) {
              loadField(field, resolved, file, overrides, values, bar.fileValues[scope], bar.fields[scope]);
            }
          }
        }
      }
      return bar;
    }

    bool removableWidget(const Store::Snapshot& snapshot, const std::string& name) {
      const auto& type = lookup(lookup(lookup(snapshot.overrides, "widget"), name), "type");
      if (name.empty()
          || name.contains('.')
          || lookup(snapshot.base, "widget").contains(name)
          || !type.is_string()
          || !barWidgetSuffix(name, type.get_ref<const std::string&>())) {
        return false;
      }
      // A group token hides its members, and a reset can reveal a masked file placement (desktop_store_test).
      const auto matches = [&](const Json& item) { return item == name; };
      for (const auto* layer : {&snapshot.base, &snapshot.overrides, &snapshot.effective}) {
        const auto protectedBy = [&](const Json& scope) {
          for (const auto& slot : barSlots) {
            const auto& items = lookup(scope, keyOf(setting(slot.id)));
            if (!items.is_null()
                && (!items.is_array()
                    || !std::ranges::all_of(items, &Json::is_string)
                    || (layer == &snapshot.base && std::ranges::any_of(items, matches)))) {
              return true;
            }
          }
          for (const auto& group : lookup(scope, wire::groups)) {
            if (std::ranges::any_of(lookup(group, wire::members), matches)) {
              return true;
            }
          }
          return false;
        };
        for (const auto& bar : lookup(*layer, "bar")) {
          if (bar.is_object() && (protectedBy(bar) || std::ranges::any_of(lookup(bar, "monitor"), protectedBy))) {
            return false;
          }
        }
      }
      return true;
    }

    void writeFields(Json& edits, const std::string& prefix, const BarFields& fields, const Values& values) {
      for (const auto& [id, edit] : fields) {
        if (edit != BarEdit::Set && edit != BarEdit::Reset) {
          continue;
        }
        const auto& field = setting(id);
        const auto* value = edit == BarEdit::Set ? &values.at(id) : nullptr;
        if (keyOf(field) == "auto_hide_mode" && field.surface()) {
          for (auto [key, mode] : {std::pair{ipc::kAutoHide, "On"}, std::pair{ipc::kSmartAutoHide, "Smart"}}) {
            edits[prefix + std::string(key)] = value ? Json(std::get<std::string>(*value) == mode) : Json(nullptr);
          }
          continue;
        }
        edits[prefix + std::string(keyOf(field))] = value ? encodeBarValue(field, *value) : Json(nullptr);
      }
    }

    void writeWidget(Json& edits, const std::string& prefix, const BarWidget& widget) {
      writeFields(edits, prefix, widget.fields, widget.values);
      for (const auto& gesture : widget.actionEdits) {
        auto action = widget.actions.find(gesture);
        edits[prefix + "actions." + gesture] = action == widget.actions.end() ? Json(nullptr) : Json(action->second);
      }
    }

    bool clearedBy(const Json& edits, const std::string& path, const Json& value) {
      if (edits.contains(path)) {
        return edits.at(path).is_null();
      }
      if (!value.is_object() || value.empty()) {
        return false;
      }
      for (const auto& [name, child] : value.items()) {
        if (!clearedBy(edits, path + "." + name, child)) {
          return false;
        }
      }
      return true;
    }

    void pruneMonitor(Json& edits, const std::string& path, const Json& original, const std::string& scope) {
      // Only Settings-created tables can disappear with their last field (desktop_store_test).
      if (!original.is_null() && lookup(original, "match") != scope) {
        return;
      }
      const auto prefix = path + ".";
      auto& pending = edits.get_ref<Json::object_t&>();
      const auto first = pending.lower_bound(prefix);
      auto it = first;
      bool reset = false;
      for (; it != pending.end() && it->first.starts_with(prefix); ++it) {
        if (it->second.is_null()) {
          reset = true;
        } else if (std::string_view(it->first).substr(prefix.size()) != "match") {
          return;
        }
      }
      if (!reset) {
        return;
      }
      for (const auto& [name, value] : original.items()) {
        if (name != "match" && !clearedBy(edits, prefix + name, value)) {
          return;
        }
      }
      pending.erase(first, it);
      if (original.is_object()) {
        edits[path] = nullptr;
      }
    }

    void readEmptySpace(
        SurfaceProfile& bar, const std::string& scope, const Json& file, const Json& saved, const WidgetActions& catalog
    ) {
      BarWidget space;
      readWidget(space, ipc::kEmptySpace, {}, lookup(file, ipc::kEmptySpace), lookup(saved, ipc::kEmptySpace), catalog);
      if (!space.fileActions.empty() || !space.actions.empty()) {
        bar.emptySpace.emplace(scope, std::move(space));
      }
    }

    bool writeSurface(Json& edits, const std::string& path, const SurfaceProfile& profile) {
      bool layoutChanged = false;
      for (const auto& [scope, key] : profile.monitorKeys) {
        if (!profile.overrides.contains(scope)) {
          edits[std::format("{}.monitor.{}", path, key)] = nullptr;
          layoutChanged = true;
        }
      }
      for (const auto& [scope, _] : profile.overrides) {
        if (!profile.monitorKeys.contains(scope)) {
          edits[std::format("{}.monitor.{}.match", path, scope)] = scope;
          layoutChanged = true;
        }
      }
      for (const auto& [scope, groupScope] : profile.groups) {
        if (groupScope.edit != BarEdit::Set && groupScope.edit != BarEdit::Reset) {
          continue;
        }
        const auto& key = profile.monitorKeys.contains(scope) ? profile.monitorKeys.at(scope) : scope;
        const auto prefix = scope.empty() ? path + "." : std::format("{}.monitor.{}.", path, key);
        edits[prefix + wire::groups] =
            groupScope.edit == BarEdit::Reset ? Json(nullptr) : encodeGroups(groupScope.groups);
      }
      for (const auto& [scope, fields] : profile.fields) {
        const auto& key = profile.monitorKeys.contains(scope) ? profile.monitorKeys.at(scope) : scope;
        const auto prefix = scope.empty() ? path + "." : std::format("{}.monitor.{}.", path, key);
        writeFields(edits, prefix, fields, scope.empty() ? profile.base : profile.overrides.at(scope));
      }
      for (const auto& [scope, space] : profile.emptySpace) {
        const auto& key = profile.monitorKeys.contains(scope) ? profile.monitorKeys.at(scope) : scope;
        const auto prefix = scope.empty() ? path + "." : std::format("{}.monitor.{}.", path, key);
        writeWidget(edits, std::format("{}{}.", prefix, ipc::kEmptySpace), space);
      }
      return layoutChanged || std::ranges::any_of(profile.fields, [](const auto& scope) {
               return std::ranges::any_of(barSlots, [&](const BarSlot& slot) {
                 const auto it = scope.second.find(slot.id);
                 return it != scope.second.end() && (it->second == BarEdit::Set || it->second == BarEdit::Reset);
               });
             });
    }
  } // namespace

  void loadBars(Model& model, const Store::Snapshot& snapshot) {
    std::vector<SurfaceProfile> bars;
    const auto& root = lookup(snapshot.effective, "bar");
    const auto add = [&](const std::string& name) {
      if (name.empty()
          || name == "order"
          || !lookup(root, name).is_object()
          || std::ranges::contains(bars, name, &SurfaceProfile::name)) {
        return;
      }
      bars.push_back(readSurface(
          name, root.at(name), lookup(lookup(snapshot.base, "bar"), name),
          lookup(lookup(snapshot.overrides, "bar"), name), lookup(lookup(snapshot.barBaseline, "bar"), name)
      ));
      for (const auto& [scope, names] : lookup(snapshot.magnifiedDocks, name).items()) {
        if (names.is_array() && std::ranges::all_of(names, &Json::is_string)) {
          bars.back().magnifiedDocks.emplace(scope, names.get<StringList>());
        }
      }
    };
    for (const auto& name : lookup(root, "order")) {
      if (name.is_string()) {
        add(name.get_ref<const std::string&>());
      }
    }
    for (const auto& [name, _] : root.items()) {
      add(name);
    }
    if (bars.empty()) {
      bars.push_back(Model::defaultSurface("default"));
      bars.back().sourceName = bars.back().name;
    }
    model.widgetActions = readWidgetActions(snapshot.widgetActions);
    BarWidgets widgets;
    for (const auto& [name, table] : lookup(snapshot.effective, "widget").items()) {
      if (!table.is_object() || name.empty() || (removableWidget(snapshot, name) && !barReferencesWidget(bars, name))) {
        continue;
      }
      auto& widget = widgets[name];
      const auto& type = lookup(table, "type");
      widget.type = type.is_string() ? type.get<std::string>() : name;
      const auto& saved = lookup(lookup(snapshot.overrides, "widget"), name);
      readWidget(
          widget, widget.type, table, lookup(lookup(snapshot.barBaseline, "widget"), name), saved, model.widgetActions
      );
    }
    for (auto& bar : bars) {
      const auto profileOf = [&](const Json& document) -> const Json& {
        return lookup(lookup(document, "bar"), bar.name);
      };
      readEmptySpace(bar, "", profileOf(snapshot.barBaseline), profileOf(snapshot.overrides), model.widgetActions);
      const auto& monitors = lookup(lookup(root, bar.name), "monitor");
      for (const auto& [scope, key] : bar.monitorKeys) {
        const auto monitorOf = [&](const Json& document) -> const Json& {
          return lookup(lookup(profileOf(document), "monitor"), key);
        };
        readEmptySpace(bar, scope, monitorOf(snapshot.base), monitorOf(snapshot.overrides), model.widgetActions);
        const auto layer = [&](const Json& document) -> const Json& {
          return lookup(monitorOf(document), ipc::kMonitorWidget);
        };
        for (const auto& [name, table] : lookup(lookup(monitors, scope), ipc::kMonitorWidget).items()) {
          const auto shared = widgets.find(name);
          if (!table.is_object() || name.empty() || (shared == widgets.end() && removableWidget(snapshot, name))) {
            continue;
          }
          const auto& type = shared == widgets.end() ? name : shared->second.type;
          readWidget(
              bar.widgets[scope][name], type, table, lookup(layer(snapshot.base), name),
              lookup(layer(snapshot.overrides), name), model.widgetActions
          );
        }
      }
    }
    BarWidgets plugins;
    const auto settingsOf = [](const Json& document, std::string_view id) -> const Json& {
      return lookup(lookup(document, "plugin_settings"), id);
    };
    for (const auto& field : widgetSettings()) {
      if (field.storage != Storage::Plugin) {
        continue;
      }
      const auto& id = field.widgetType;
      auto& plugin = plugins[id];
      // shortcut: config paths split at dots, so such names stay read-only until the IPC accepts path segments.
      if (id.contains('.') || field.widgetKey.contains('.')) {
        plugin.fields[field.id] = BarEdit::Unsupported;
        continue;
      }
      loadField(
          field, settingsOf(snapshot.effective, id), settingsOf(snapshot.base, id), settingsOf(snapshot.overrides, id),
          plugin.values, plugin.fileValues, plugin.fields
      );
    }
    model.loadBars(std::move(bars), std::move(widgets), std::move(plugins));
  }

  Result appendBarEdits(const Model& model, const Store::Snapshot& saved, const Store::Snapshot& current, Json& edits) {
    for (const auto& [id, plugin] : model.pluginSettings()) {
      writeFields(edits, "plugin_settings." + id + ".", plugin.fields, plugin.values);
    }
    const auto& oldBars = lookup(saved.effective, "bar");
    const auto& liveBars = lookup(current.effective, "bar");
    const auto& stored = lookup(saved.overrides, "bar");
    StringList order;
    bool layoutChanged = false;
    for (const auto& bar : model.bars()) {
      order.push_back(bar.name);
      const auto path = "bar." + bar.name;
      const auto& source = bar.sourceName;
      if (source != bar.name) {
        layoutChanged = true;
        const auto& original = lookup(stored, source);
        edits[path] = original.is_object() ? original : Json::object();
        if (!source.empty()) {
          // Renaming an implicit bar loses its profile. Preserve only differences from an ordinary bar.
          BarFields inherited;
          for (const auto& field : settings()) {
            if (field.surface() && !present(original, field) && bar.base.at(field.id) != field.initial) {
              inherited.emplace(field.id, BarEdit::Set);
            }
          }
          writeFields(edits, path + ".", inherited, bar.base);
        }
      }
      if (oldBars.contains(source) && !liveBars.contains(source)) {
        return std::unexpected("Desktop bar removed: " + source);
      }
      if (std::ranges::any_of(
              bar.groups,
              [](const auto& scope) { return scope.second.edit == BarEdit::Set || scope.second.edit == BarEdit::Reset; }
          )
          && lookup(oldBars, source) != lookup(liveBars, source)) {
        return std::unexpected("Desktop bar layout changed");
      }
      layoutChanged |= writeSurface(edits, path, bar);
    }
    for (const auto& [name, table] : stored.items()) {
      if (table.is_object() && oldBars.contains(name) && !std::ranges::contains(order, name)) {
        edits["bar." + name] = nullptr;
        layoutChanged = true;
      }
    }
    if (lookup(oldBars, "order") != order && (oldBars.contains("order") || order != StringList{"default"})) {
      if (lookup(liveBars, "order") != lookup(oldBars, "order")) {
        return std::unexpected("Desktop bar order changed");
      }
      edits["bar.order"] = order;
      layoutChanged = true;
    }
    if (layoutChanged) {
      for (const auto& [name, _] : lookup(saved.overrides, "widget").items()) {
        const auto it = model.barWidgets().find(name);
        const bool reclaimed = it != model.barWidgets().end() && it->second.added;
        if ((!reclaimed && barReferencesWidget(model.bars(), name)) || !removableWidget(saved, name)) {
          continue;
        }
        if (oldBars != liveBars || lookup(saved.base, "bar") != lookup(current.base, "bar")) {
          return std::unexpected("Desktop bar layout changed");
        }
        edits["widget." + name] = nullptr;
      }
    }
    for (const auto& [name, widget] : model.barWidgets()) {
      const auto path = "widget." + name;
      if (!widget.added && ((widget.fields.empty() && widget.actionEdits.empty()) || edits.contains(path))) {
        continue;
      }
      const auto prefix = path + ".";
      if (widget.added && !edits.contains(path) && lookup(current.effective, "widget").contains(name)) {
        return std::unexpected("Desktop widget already exists: " + name);
      }
      if (lookup(lookup(current.effective, "widget"), name).contains("type")
          && lookup(lookup(current.effective, "widget"), name).at("type") != model.widgetType(name)) {
        return std::unexpected("Desktop widget type changed: " + name);
      }
      if (widget.added) {
        edits[prefix + "type"] = widget.type;
      }
      writeWidget(edits, prefix, widget);
    }
    for (const auto& bar : model.bars()) {
      const auto& monitors = lookup(lookup(stored, bar.sourceName), "monitor");
      for (const auto& [scope, _] : bar.overrides) {
        const auto local = bar.widgets.find(scope);
        if (!layoutChanged && local == bar.widgets.end() && !bar.emptySpace.contains(scope)) {
          continue;
        }
        const auto& key = bar.monitorKeys.contains(scope) ? bar.monitorKeys.at(scope) : scope;
        const auto path = std::format("bar.{}.monitor.{}", bar.name, key);
        const auto prefix = std::format("{}.{}.", path, ipc::kMonitorWidget);
        if (layoutChanged) {
          for (const auto& [name, table] : lookup(lookup(monitors, key), ipc::kMonitorWidget).items()) {
            if (edits.contains("widget." + name)) {
              edits[prefix + name] = nullptr;
            }
          }
        }
        if (local != bar.widgets.end()) {
          for (const auto& [name, widget] : local->second) {
            if (widget.actionEdits.empty() && !std::ranges::any_of(widget.fields, [](const auto& entry) {
                  return entry.second == BarEdit::Set || entry.second == BarEdit::Reset;
                })) {
              continue;
            }
            const auto shared = model.barWidgets().find(name);
            if (edits.contains("widget." + name) && (shared == model.barWidgets().end() || !shared->second.added)) {
              continue;
            }
            const auto match = std::format("bar.{}.monitor.{}.match", bar.sourceName, key);
            if (atPath(saved.base, match) != atPath(current.base, match)
                || atPath(saved.overrides, match) != atPath(current.overrides, match)) {
              return std::unexpected("Desktop bar display changed: " + scope);
            }
            const auto& oldType = lookup(lookup(lookup(saved.effective, "widget"), name), "type");
            if (oldType != lookup(lookup(lookup(current.effective, "widget"), name), "type")) {
              return std::unexpected("Desktop widget type changed: " + name);
            }
            writeWidget(edits, prefix + name + ".", widget);
          }
        }
        if (!bar.fileMonitors.contains(scope) && bar.name == bar.sourceName) {
          pruneMonitor(edits, path, lookup(monitors, key), scope);
        }
      }
    }
    return {};
  }
} // namespace pollen::desktop
