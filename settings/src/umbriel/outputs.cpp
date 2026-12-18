#include "umbriel/document.h"
#include "umbriel/values.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace pollen::umbriel {
  namespace {
    std::vector<Monitor> readMonitors(const Json& outputs) {
      std::vector<Monitor> monitors;
      for (const auto& output : outputs) {
        const auto& name = lookup(output, "name");
        if (!name.is_string() || name.get_ref<const std::string&>().empty()) {
          continue;
        }
        Monitor monitor{.name = name.get<std::string>()};
        if (const auto& identity = lookup(output, "config_name"); identity.is_string()) {
          monitor.configName = identity.get<std::string>();
        }
        const auto& size = lookup(output, "logical_size");
        const auto& pos = lookup(output, "position");
        if (lookup(size, "width").is_number_integer() && lookup(size, "height").is_number_integer()) {
          monitor.width = size.at("width").get<int>();
          monitor.height = size.at("height").get<int>();
          if (monitor.width > 0
              && monitor.height > 0
              && lookup(pos, "x").is_number_integer()
              && lookup(pos, "y").is_number_integer()) {
            monitor.position = {pos.at("x").get<int>(), pos.at("y").get<int>()};
          }
        }
        auto& defaults = monitor.defaults;
        if (const auto& enabled = lookup(output, "enabled"); enabled.is_boolean()) {
          defaults["output.enabled"] = enabled.get<bool>();
        }
        if (const auto& scale = lookup(output, "scale"); scale.is_number() && scale >= 0.25 && scale <= 4) {
          defaults["output.scale"] = std::format("{:g}%", scale.get<double>() * 100);
        }
        if (const auto& transform = lookup(output, "transform"); transform.is_string()) {
          if (auto value = displayValue(setting("output.transform"), transform.get<std::string>())) {
            defaults["output.transform"] = *value;
          }
        }
        for (const auto& mode : lookup(output, "modes")) {
          const auto& width = lookup(mode, "width");
          const auto& height = lookup(mode, "height");
          const auto& refresh = lookup(mode, "refresh_mhz");
          if (!width.is_number_integer()
              || !height.is_number_integer()
              || !refresh.is_number_integer()
              || width <= 0
              || height <= 0) {
            continue;
          }
          auto& item = monitor.modes.emplace_back(
              std::format("{} × {}", width.get<int>(), height.get<int>()),
              refresh > 0 ? std::format("{} Hz", refresh.get<double>() / 1000) : std::string{}
          );
          if (lookup(mode, "current") == true
              || (!defaults.contains("output.mode") && lookup(mode, "preferred") == true)) {
            defaults["output.mode"] = item.resolution;
            if (!item.refresh.empty()) {
              defaults["output.refresh"] = item.refresh;
            }
          }
        }
        monitors.push_back(std::move(monitor));
      }
      return monitors;
    }

    std::string outputKey(const Json& root, const std::string& name) {
      for (const auto& [key, table] : root.items()) {
        if (StringUtils::toLower(key) == StringUtils::toLower(name)) {
          return key;
        }
      }
      return {};
    }

    Result readWorkspaces(const Json& table, Values& fields) {
      const auto& value = lookup(table, "workspaces");
      if (value.is_null()) {
        return {};
      }
      if (value.is_number_integer()) {
        if (value < 1 || value > 64) {
          return std::unexpected("Invalid workspace count");
        }
        fields["output.workspaces"] = "Fixed count";
        fields["output.workspaces.count"] = value.get<int>();
      } else if (value.is_array()) {
        if (value.empty() || value.size() > 64) {
          return std::unexpected("Invalid workspace count");
        }
        StringList names;
        for (const auto& item : value) {
          if (!item.is_string()
              || item.get_ref<const std::string&>().empty()
              || std::ranges::contains(names, item.get_ref<const std::string&>())) {
            return std::unexpected("Invalid workspace name");
          }
          names.push_back(item.get_ref<const std::string&>());
        }
        fields["output.workspaces"] = "Named";
        fields["output.workspaces.names"] = std::move(names);
      } else if (value == "dynamic" || value == "global") {
        fields["output.workspaces"] = value == "global" ? "Global" : "Dynamic";
      } else {
        return std::unexpected("Invalid workspace mode");
      }
      return {};
    }

    void writeWorkspaces(Json& table, const Values& fields) {
      if (!fields.contains("output.workspaces")) {
        table.erase("workspaces");
        return;
      }
      auto mode = std::get<std::string>(fields.at("output.workspaces"));
      if (mode == "Fixed count") {
        const auto& count = setting("output.workspaces.count");
        table["workspaces"] = std::get<int>(fields.contains(count.id) ? fields.at(count.id) : count.initial);
      } else if (mode == "Named") {
        if (!fields.contains("output.workspaces.names")) {
          return;
        }
        const auto& names = std::get<StringList>(fields.at("output.workspaces.names"));
        if (names.empty()) {
          table.erase("workspaces");
          return;
        }
        patch(table, "workspaces", names);
      } else {
        table["workspaces"] = StringUtils::toLower(mode);
      }
    }

    bool skipOutputField(const Setting& field) {
      return !field.id.starts_with("output.")
          || field.id.starts_with("output.workspaces")
          || field.id == "output.mode"
          || field.id == "output.refresh"
          || field.id == "output.scale";
    }

    void writeMode(Json& table, const Values& fields) {
      if (!fields.contains("output.mode")) {
        table.erase("mode");
        return;
      }
      const auto& mode = fields.at("output.mode");
      auto text = StringUtils::replaceAll(std::get<std::string>(mode), " × ", "x");
      if (fields.contains("output.refresh")) {
        const auto& rate = std::get<std::string>(fields.at("output.refresh"));
        text += "@" + rate.substr(0, rate.find(' '));
      }
      table["mode"] = text;
    }
    // Inherited display and workspace values share one lookup. Only local values go into the editable layers.
    Result
    decodeOutputs(const Model& model, const Json& document, Displays& displays, std::vector<Values>* workspaces) {
      const auto& root = lookup(document, "output");
      if (!root.is_null() && !root.is_object()) {
        return std::unexpected("Expected [output]");
      }
      for (const auto& monitor : model.monitors()) {
        auto& display = displays.outputs.emplace_back();
        auto& workspace = workspaces ? workspaces->emplace_back() : display;
        const auto& node = lookup(root, outputKey(root, monitor.configName));
        if (node.is_null()) {
          continue;
        }
        if (!node.is_object()) {
          return std::unexpected("Invalid output " + monitor.name);
        }
        if (auto result = readWorkspaces(node, workspace); !result) {
          return result;
        }
        if (node.contains("mode")) {
          const auto* mode = node["mode"].get_ptr<const std::string*>();
          if (!mode) {
            return std::unexpected("Invalid mode for " + monitor.name);
          }
          auto at = mode->find('@');
          display["output.mode"] = StringUtils::replaceAll(mode->substr(0, at), "x", " × ");
          if (at != std::string::npos) {
            display["output.refresh"] = mode->substr(at + 1) + " Hz";
          }
        }
        if (node.contains("scale")) {
          const auto& scale = node["scale"];
          if (!scale.is_number() || scale < 0.25 || scale > 4) {
            return std::unexpected("Invalid scale for " + monitor.name);
          }
          display["output.scale"] = std::format("{:g}%", scale.get<double>() * 100);
        }
        if (const auto& pos = lookup(node, "position"); !pos.is_null()) {
          if (!pos.is_array() || pos.size() != 2 || !pos[0].is_number_integer() || !pos[1].is_number_integer()) {
            return std::unexpected("Invalid position for " + monitor.name);
          }
          displays.positions[displays.outputs.size() - 1] = {pos[0].get<int>(), pos[1].get<int>()};
        }
        for (const auto& field : settings()) {
          if (skipOutputField(field)) {
            continue;
          }
          auto& fields = field.page == "displays" ? display : workspace;
          if (auto result = readField(node, std::string_view(field.id).substr(7), field, fields); !result) {
            return result;
          }
        }
      }
      return {};
    }
  } // namespace

  Result readOutputs(Model& model, const Json& document, const Json& base, const Json& outputs) {
    auto monitors = readMonitors(outputs);
    if (monitors.empty()) {
      monitors = model.monitors();
    }
    // Umbriel prefers a monitor identity to its connector. Reuse the spelling of the winning table.
    for (auto& monitor : monitors) {
      const auto match = [&](const std::string& name) {
        auto saved = outputKey(lookup(document, "output"), name);
        return saved.empty() ? outputKey(lookup(base, "output"), name) : saved;
      };
      auto key = monitor.configName.empty() ? std::string{} : match(monitor.configName);
      if (key.empty()) {
        key = match(monitor.name);
      }
      monitor.configName = key.empty() ? monitor.name : key;
    }
    model.setMonitors(std::move(monitors));
    Displays displays, inherited;
    std::vector<Values> workspaces;
    if (auto result = decodeOutputs(model, document, displays, &workspaces); !result) {
      return result;
    }
    if (auto result = decodeOutputs(model, base, inherited, nullptr); !result) {
      return result;
    }
    model.loadOutputs(std::move(displays), std::move(workspaces), std::move(inherited));
    return {};
  }

  Result writeOutputs(const Model& model, Json& document) {
    const auto& displays = model.displays();
    for (std::size_t i = 0; i < model.monitors().size(); ++i) {
      const auto& monitor = model.monitors()[i];
      const auto& workspace = model.workspaceOverrides()[i];
      const auto& display = displays.outputs[i];
      const auto& key = monitor.configName;
      auto table = lookup(lookup(document, "output"), key);
      if (table.is_null()) {
        table = Json::object();
      }
      writeWorkspaces(table, workspace);
      writeMode(table, display);
      if (auto scale = display.find("output.scale"); scale != display.end()) {
        const auto& label = std::get<std::string>(scale->second);
        const auto number = outputScale(label);
        if (!number) {
          return std::unexpected("Invalid scale for " + monitor.name);
        }
        const auto& previous = lookup(table, "scale");
        if (!previous.is_number() || label != std::format("{:g}%", previous.get<double>() * 100)) {
          table["scale"] = *number;
        }
      } else {
        table.erase("scale");
      }
      if (const auto pos = displays.positions.find(i); pos != displays.positions.end()) {
        table["position"] = {pos->second.x, pos->second.y};
      } else {
        table.erase("position");
      }
      for (const auto& field : settings()) {
        if (skipOutputField(field)) {
          continue;
        }
        auto fieldKey = std::string_view(field.id).substr(7);
        const auto& fields = field.page == "displays" ? display : workspace;
        if (auto result = writeField(table, fieldKey, field, fields); !result) {
          return result;
        }
      }
      if (table.empty()) {
        if (document.contains("output") && document["output"].erase(key) && document["output"].empty()) {
          document.erase("output");
        }
      } else {
        document["output"][key] = std::move(table);
      }
    }
    return {};
  }
} // namespace pollen::umbriel
