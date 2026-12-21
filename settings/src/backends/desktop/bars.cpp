#include "backends/desktop/bars.h"

#include "backends/config_document.h"
#include "backends/desktop/bar_value.h"
#include "pollen-desktop-ipc/bar.h"

#include <algorithm>
#include <format>

namespace pollen::desktop {
  namespace {
    std::string_view keyOf(const Setting& field) {
      return field.storage == Storage::Widget ? std::string_view(field.widgetKey)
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

    void loadField(const Setting& field, const Json& effective, const Json& saved, Values& values, BarFields& fields) {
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

    SurfaceProfile readSurface(const std::string& name, const Json& effective, const Json& base, const Json& saved) {
      auto bar = Model::defaultSurface(name);
      bar.sourceName = name;
      bar.fromFile = base.is_object();
      for (const auto& field : settings()) {
        if (field.surface()) {
          loadField(field, effective, saved, bar.base, bar.fields[""]);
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
          for (const auto& field : settings()) {
            if (field.surface() && (present(file, field) || present(overrides, field))) {
              loadField(field, resolved, overrides, values, bar.fields[scope]);
            }
          }
        }
      }
      return bar;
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
    void writeSurface(Json& edits, const std::string& path, const SurfaceProfile& profile) {
      for (const auto& [scope, key] : profile.monitorKeys) {
        if (!profile.overrides.contains(scope)) {
          edits[std::format("{}.monitor.{}", path, key)] = nullptr;
        }
      }
      for (const auto& [scope, _] : profile.overrides) {
        if (!profile.monitorKeys.contains(scope)) {
          edits[std::format("{}.monitor.{}.match", path, scope)] = scope;
        }
      }
      for (const auto& [scope, fields] : profile.fields) {
        const auto& key = profile.monitorKeys.contains(scope) ? profile.monitorKeys.at(scope) : scope;
        const auto prefix = scope.empty() ? path + "." : std::format("{}.monitor.{}.", path, key);
        writeFields(edits, prefix, fields, scope.empty() ? profile.base : profile.overrides.at(scope));
      }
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
          lookup(lookup(snapshot.overrides, "bar"), name)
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
    BarWidgets widgets;
    for (const auto& [name, table] : lookup(snapshot.effective, "widget").items()) {
      if (!table.is_object() || name.empty()) {
        continue;
      }
      auto& widget = widgets[name];
      const auto& type = lookup(table, "type");
      widget.type = type.is_string() ? type.get<std::string>() : name;
      const auto& saved = lookup(lookup(snapshot.overrides, "widget"), name);
      for (const auto& field : widgetSettings()) {
        if (field.widgetType == widget.type || field.widgetType == "common") {
          loadField(field, table, saved, widget.values, widget.fields);
        }
      }
    }
    model.loadBars(std::move(bars), std::move(widgets));
  }

  Result appendBarEdits(const Model& model, const Store::Snapshot& saved, const Store::Snapshot& current, Json& edits) {
    const auto& oldBars = lookup(saved.effective, "bar");
    const auto& liveBars = lookup(current.effective, "bar");
    const auto& stored = lookup(saved.overrides, "bar");
    StringList order;
    for (const auto& bar : model.bars()) {
      order.push_back(bar.name);
      const auto path = "bar." + bar.name;
      const auto& source = bar.sourceName;
      if (source != bar.name) {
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
      writeSurface(edits, path, bar);
    }
    for (const auto& [name, table] : stored.items()) {
      if (table.is_object() && oldBars.contains(name) && !std::ranges::contains(order, name)) {
        edits["bar." + name] = nullptr;
      }
    }
    if (lookup(oldBars, "order") != order && (oldBars.contains("order") || order != StringList{"default"})) {
      if (lookup(liveBars, "order") != lookup(oldBars, "order")) {
        return std::unexpected("Desktop bar order changed");
      }
      edits["bar.order"] = order;
    }
    for (const auto& [name, widget] : model.barWidgets()) {
      if (widget.fields.empty() && !widget.added) {
        continue;
      }
      const auto prefix = "widget." + name + ".";
      if (lookup(lookup(current.effective, "widget"), name).contains("type")
          && lookup(lookup(current.effective, "widget"), name).at("type") != model.widgetType(name)) {
        return std::unexpected("Desktop widget type changed: " + name);
      }
      if (widget.added) {
        edits[prefix + "type"] = widget.type;
      }
      writeFields(edits, prefix, widget.fields, widget.values);
    }
    return {};
  }
} // namespace pollen::desktop
