#include "umbriel/document.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace pollen::umbriel {
  namespace {
    Result readWorkspaces(const toml::table& table, Values& fields) {
      auto value = table["workspaces"];
      if (!value) {
        return {};
      }
      if (value.is_integer()) {
        auto count = value.value<int>();
        if (!count || *count < 1 || *count > 64) {
          return std::unexpected("Invalid workspace count");
        }
        fields["output.workspaces"] = "Fixed count";
        fields["output.workspaces.count"] = *count;
      } else if (value.is_array()) {
        if (value.as_array()->empty() || value.as_array()->size() > 64) {
          return std::unexpected("Invalid workspace count");
        }
        StringList names;
        for (const auto& item : *value.as_array()) {
          if (!item.is_string()
              || item.as_string()->get().empty()
              || std::ranges::contains(names, item.as_string()->get())) {
            return std::unexpected("Invalid workspace name");
          }
          names.push_back(item.as_string()->get());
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

    void writeWorkspaces(toml::table& table, const Values& fields) {
      if (!fields.contains("output.workspaces")) {
        table.erase("workspaces");
        return;
      }
      auto mode = std::get<std::string>(fields.at("output.workspaces"));
      if (mode == "Fixed count") {
        const auto& count = setting("output.workspaces.count");
        table.insert_or_assign(
            "workspaces", std::get<int>(fields.contains(count.id) ? fields.at(count.id) : count.initial)
        );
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
        table.insert_or_assign("workspaces", StringUtils::toLower(mode));
      }
    }

    bool skipOutputField(const Setting& field) {
      return !field.id.starts_with("output.")
          || field.id.starts_with("output.workspaces")
          || field.id == "output.mode"
          || field.id == "output.refresh"
          || field.id == "output.scale";
    }

    void writeMode(toml::table& table, const Monitor& monitor, const Values& fields) {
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
      table.insert_or_assign("mode", text);
    }
    // Inherited display and workspace values share one lookup. Only local values go into the editable layers.
    Result decodeOutputs(
        const Model& model, const toml::table& document, Displays& displays, std::vector<Values>* workspaces
    ) {
      auto root = document["output"];
      if (root && !root.is_table()) {
        return std::unexpected("Expected [output]");
      }
      bool positioned = true;
      for (const auto& monitor : model.monitors()) {
        auto& display = displays.outputs.emplace_back();
        auto& workspace = workspaces ? workspaces->emplace_back() : display;
        auto node = root[monitor.name];
        if (!node) {
          positioned = false;
          continue;
        }
        const auto* table = node.as_table();
        if (!table) {
          return std::unexpected("Invalid output " + monitor.name);
        }
        if (auto result = readWorkspaces(*table, workspace); !result && workspaces) {
          return result;
        }
        if (node["mode"]) {
          auto mode = node["mode"].value<std::string>();
          if (!mode) {
            return std::unexpected("Invalid mode for " + monitor.name);
          }
          auto at = mode->find('@');
          display["output.mode"] = StringUtils::replaceAll(mode->substr(0, at), "x", " × ");
          if (at != std::string::npos) {
            display["output.refresh"] = mode->substr(at + 1) + " Hz";
          }
        }
        if (node["scale"]) {
          auto scale = node["scale"].value<double>();
          if (!scale || !std::isfinite(*scale) || *scale < 0.25 || *scale > 4) {
            return std::unexpected("Invalid scale for " + monitor.name);
          }
          display["output.scale"] = std::format("{:g}%", *scale * 100);
        }
        if (auto pos = node["position"]; pos) {
          if (!pos.is_array() || pos.as_array()->size() != 2 || !pos[0].value<int>() || !pos[1].value<int>()) {
            return std::unexpected("Invalid position for " + monitor.name);
          }
          displays.positions.emplace_back(pos[0].value_or(0), pos[1].value_or(0));
        } else {
          positioned = false;
        }
        for (const auto& field : settings()) {
          if (skipOutputField(field)) {
            continue;
          }
          auto& fields = field.page == "displays" ? display : workspace;
          if (auto result = readField(*table, std::string_view(field.id).substr(7), field, fields);
              !result && workspaces) {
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

  Result readOutputs(Model& model, const toml::table& document, const toml::table& packaged) {
    Displays displays, inherited;
    std::vector<Values> workspaces;
    if (auto result = decodeOutputs(model, document, displays, &workspaces); !result) {
      return result;
    }
    if (auto result = decodeOutputs(model, packaged, inherited, nullptr); !result) {
      return result;
    }
    model.loadOutputs(std::move(displays), std::move(workspaces), std::move(inherited));
    return {};
  }

  Result writeOutputs(const Model& model, toml::table& document) {
    const auto& displays = model.displays();
    for (std::size_t i = 0; i < model.monitors().size(); ++i) {
      const auto& monitor = model.monitors()[i];
      const auto& workspace = model.workspaceOverrides()[i];
      const auto& display = displays.outputs[i];
      toml::table table;
      if (auto* saved = document["output"][monitor.name].as_table()) {
        table = *saved;
      }
      writeWorkspaces(table, workspace);
      writeMode(table, monitor, display);
      if (auto scale = display.find("output.scale"); scale != display.end()) {
        const auto& label = std::get<std::string>(scale->second);
        const auto number = StringUtils::parseDotDecimal<double>(std::string_view(label).substr(0, label.size() - 1));
        if (!number) {
          return std::unexpected("Invalid scale for " + monitor.name);
        }
        const auto previous = table["scale"].value<double>();
        if (!previous || label != std::format("{:g}%", *previous * 100)) {
          table.insert_or_assign("scale", *number / 100);
        }
      }
      if (!displays.positions.empty()) {
        auto [x, y] = displays.positions[i];
        table.insert_or_assign("position", toml::array{x, y});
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
        if (auto* outputs = document["output"].as_table();
            outputs && outputs->erase(monitor.name) && outputs->empty()) {
          document.erase("output");
        }
      } else {
        auto& root = *document.insert("output", toml::table{}).first->second.as_table();
        root.insert_or_assign(monitor.name, std::move(table));
      }
    }
    return {};
  }
} // namespace pollen::umbriel
