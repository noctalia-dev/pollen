#include "umbriel/document.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace pollen::umbriel {
  namespace {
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

    void writeMode(Json& table, const Monitor& monitor, const Values& fields) {
      if (!fields.contains("output.mode") && !fields.contains("output.refresh")) {
        table.erase("mode");
        return;
      }
      const auto& mode = fields.contains("output.mode") ? fields.at("output.mode") : monitor.defaults.at("output.mode");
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
      bool positioned = true;
      for (const auto& monitor : model.monitors()) {
        auto& display = displays.outputs.emplace_back();
        auto& workspace = workspaces ? workspaces->emplace_back() : display;
        const auto& node = lookup(root, monitor.name);
        if (node.is_null()) {
          positioned = false;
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
          displays.positions.emplace_back(pos[0].get<int>(), pos[1].get<int>());
        } else {
          positioned = false;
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
      if (!positioned) {
        displays.positions.clear();
      }
      return {};
    }
  } // namespace

  Result readOutputs(Model& model, const Json& document, const Json& base) {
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
      auto table = lookup(lookup(document, "output"), monitor.name);
      if (table.is_null()) {
        table = Json::object();
      }
      writeWorkspaces(table, workspace);
      writeMode(table, monitor, display);
      if (auto scale = display.find("output.scale"); scale != display.end()) {
        const auto& label = std::get<std::string>(scale->second);
        const auto number = StringUtils::parseDotDecimal<double>(std::string_view(label).substr(0, label.size() - 1));
        if (!number) {
          return std::unexpected("Invalid scale for " + monitor.name);
        }
        const auto& previous = lookup(table, "scale");
        if (!previous.is_number() || label != std::format("{:g}%", previous.get<double>() * 100)) {
          table["scale"] = *number / 100;
        }
      } else {
        table.erase("scale");
      }
      if (!displays.positions.empty()) {
        auto [x, y] = displays.positions[i];
        table["position"] = {x, y};
      }
      for (const auto& field : settings()) {
        if (skipOutputField(field)) {
          continue;
        }
        auto key = std::string_view(field.id).substr(7);
        const auto& fields = field.page == "displays" ? display : workspace;
        if (auto result = writeField(table, key, field, fields); !result) {
          return result;
        }
      }
      if (table.empty()) {
        if (document.contains("output") && document["output"].erase(monitor.name) && document["output"].empty()) {
          document.erase("output");
        }
      } else {
        document["output"][monitor.name] = std::move(table);
      }
    }
    return {};
  }
} // namespace pollen::umbriel
