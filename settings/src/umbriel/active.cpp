#include "umbriel-ipc/client.h"
#include "umbriel/document.h"

#include <chrono>
#include <set>

namespace pollen::umbriel {
  namespace {
    // Reuse the same field decoders for config-get and the local TOML document.
    template <class Container> void append(Container& parent, std::string_view key, const nlohmann::json& value) {
      auto insert = [&](auto item) {
        if constexpr (std::is_same_v<Container, toml::table>) {
          parent.insert(key, std::move(item));
        } else {
          parent.push_back(std::move(item));
        }
      };
      if (value.is_object()) {
        toml::table table;
        for (const auto& [name, child] : value.items()) {
          append(table, name, child);
        }
        insert(std::move(table));
      } else if (value.is_array()) {
        toml::array array;
        for (const auto& child : value) {
          append(array, {}, child);
        }
        insert(std::move(array));
      } else if (value.is_boolean()) {
        insert(value.get<bool>());
      } else if (value.is_number_integer()) {
        insert(value.get<std::int64_t>());
      } else if (value.is_number_float()) {
        insert(value.get<double>());
      } else if (value.is_string()) {
        insert(value.get<std::string>());
      }
      // A null leaf denotes an unset option.
    }

    std::string_view section(std::string_view id) { return id.substr(0, id.find_first_of(".[")); }
  } // namespace

  std::expected<toml::table, std::string>
  readActive(std::string_view socket, const toml::table& saved, const toml::table* edits) {
    toml::table result;
    if (socket.empty()) {
      return result;
    }
    std::set<std::string_view> sections;
    if (!edits) {
      for (const auto& field : settings()) {
        if (field.owner == Owner::Compositor) {
          sections.insert(section(field.id));
        }
      }
    }
    // Before writing a list, check the latest selectors, even if Umbriel reloaded since the window opened.
    for (const auto& [page, group] : defaultCollections()) {
      if (!edits || saved.at_path(group.path()) != edits->at_path(group.path())) {
        sections.insert(section(group.path()));
      }
    }
    if (!edits
        || saved["keybinds"] != (*edits)["keybinds"]
        || saved["general"]["mod_key"] != (*edits)["general"]["mod_key"]) {
      sections.insert("keybinds");
      sections.insert("general");
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(750);
    for (auto key : sections) {
      auto value = ipc::configGet(socket, key, deadline);
      if (!value) {
        return std::unexpected(value.error());
      }
      if (!value->is_null() && !value->is_object() && !value->is_array()) {
        return std::unexpected("Invalid Umbriel section: " + std::string(key));
      }
      append(result, key, *value);
    }
    // config-get returns the effective config, which can already include our own file.
    // Subtract one matching row per saved entry, never all rules for the same app.
    if (auto* shortcuts = result["keybinds"].as_table()) {
      if (edits) {
        for (const auto& [key, node] : *shortcuts) {
          if (!saved["keybinds"][key.str()] && (*edits)["keybinds"][key.str()]) {
            return std::unexpected("Duplicate shortcut: " + std::string(key.str()));
          }
        }
      }
      if (const auto* local = saved["keybinds"].as_table()) {
        for (const auto& [key, value] : *local) {
          if ((*shortcuts)[key.str()] == saved["keybinds"][key.str()]) {
            shortcuts->erase(key.str());
          }
        }
      }
    }
    for (const auto& [page, group] : defaultCollections()) {
      auto* rows = result.at_path(group.path()).as_array();
      const auto* local = saved.at_path(group.path()).as_array();
      if (rows && local) {
        for (const auto& item : *local) {
          for (auto index = rows->size(); index > 0; --index) {
            if (toml::node_view{(*rows)[index - 1]} == toml::node_view{item}) {
              rows->erase(rows->begin() + static_cast<std::ptrdiff_t>(index - 1));
              break;
            }
          }
        }
      }
    }
    return result;
  }
} // namespace pollen::umbriel
