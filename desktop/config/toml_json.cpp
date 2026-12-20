#include "config/toml_json.h"

#include "config/config_merge.h"

namespace noctalia::config {

  namespace {

    nlohmann::json tomlNodeToJson(const toml::node& node) {
      if (const auto* tbl = node.as_table()) {
        return tomlTableToJson(*tbl);
      }
      if (const auto* arr = node.as_array()) {
        nlohmann::json out = nlohmann::json::array();
        for (const auto& item : *arr) {
          out.push_back(tomlNodeToJson(item));
        }
        return out;
      }
      if (const auto* b = node.as_boolean()) {
        return b->get();
      }
      if (const auto* i = node.as_integer()) {
        return i->get();
      }
      if (const auto* d = node.as_floating_point()) {
        return d->get();
      }
      if (const auto* s = node.as_string()) {
        return s->get();
      }
      return nullptr;
    }

    std::expected<void, std::string> appendJsonToTomlArray(const nlohmann::json& value, toml::array& target);

    std::expected<void, std::string> assignJsonToTomlTable(const nlohmann::json& obj, toml::table& target) {
      for (const auto& [key, val] : obj.items()) {
        if (val.is_object()) {
          toml::table child;
          if (auto res = assignJsonToTomlTable(val, child); !res) {
            return res;
          }
          target.insert_or_assign(key, std::move(child));
        } else if (val.is_array()) {
          toml::array arr;
          if (auto res = appendJsonToTomlArray(val, arr); !res) {
            return res;
          }
          target.insert_or_assign(key, std::move(arr));
        } else if (val.is_boolean()) {
          target.insert_or_assign(key, val.get<bool>());
        } else if (val.is_number_integer()) {
          target.insert_or_assign(key, val.get<std::int64_t>());
        } else if (val.is_number_unsigned()) {
          target.insert_or_assign(key, static_cast<std::int64_t>(val.get<std::uint64_t>()));
        } else if (val.is_number_float()) {
          target.insert_or_assign(key, val.get<double>());
        } else if (val.is_string()) {
          target.insert_or_assign(key, val.get<std::string>());
        } else {
          return std::unexpected("unsupported value type for key '" + key + "'");
        }
      }
      return {};
    }

    std::expected<void, std::string> appendJsonToTomlArray(const nlohmann::json& value, toml::array& target) {
      for (const auto& item : value) {
        if (item.is_object()) {
          toml::table child;
          if (auto res = assignJsonToTomlTable(item, child); !res) {
            return res;
          }
          target.push_back(std::move(child));
        } else if (item.is_array()) {
          toml::array nested;
          if (auto res = appendJsonToTomlArray(item, nested); !res) {
            return res;
          }
          target.push_back(std::move(nested));
        } else if (item.is_boolean()) {
          target.push_back(item.get<bool>());
        } else if (item.is_number_integer()) {
          target.push_back(item.get<std::int64_t>());
        } else if (item.is_number_unsigned()) {
          target.push_back(static_cast<std::int64_t>(item.get<std::uint64_t>()));
        } else if (item.is_number_float()) {
          target.push_back(item.get<double>());
        } else if (item.is_string()) {
          target.push_back(item.get<std::string>());
        } else {
          return std::unexpected("unsupported array element type");
        }
      }
      return {};
    }

  } // namespace

  nlohmann::json tomlTableToJson(const toml::table& table) {
    nlohmann::json out = nlohmann::json::object();
    for (const auto& [key, val] : table) {
      out[std::string(key.str())] = tomlNodeToJson(val);
    }
    return out;
  }

  std::expected<std::vector<std::string>, std::string> splitConfigPath(std::string_view key) {
    if (key.empty()) {
      return std::unexpected("override key must not be empty");
    }
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= key.size()) {
      const auto dot = key.find('.', start);
      const auto part = key.substr(start, dot == std::string_view::npos ? key.size() - start : dot - start);
      if (part.empty()) {
        return std::unexpected("invalid override key '" + std::string(key) + "'");
      }
      parts.emplace_back(part);
      if (dot == std::string_view::npos) {
        break;
      }
      start = dot + 1;
    }
    return parts;
  }

  std::expected<void, std::string> setTomlDotted(toml::table& root, std::string_view key, const nlohmann::json& value) {
    auto parts = splitConfigPath(key);
    if (!parts) {
      return std::unexpected(parts.error());
    }
    toml::table* cur = &root;
    for (std::size_t i = 0; i + 1 < parts->size(); ++i) {
      const auto& part = (*parts)[i];
      if (auto* existing = (*cur)[part].as_table()) {
        cur = existing;
      } else {
        auto [it, _] = cur->insert_or_assign(part, toml::table{});
        cur = it->second.as_table();
      }
    }
    const auto& leaf = parts->back();
    if (value.is_object()) {
      toml::table delta;
      if (auto res = assignJsonToTomlTable(value, delta); !res) {
        return res;
      }
      if (auto* existing = (*cur)[leaf].as_table()) {
        deepMerge(*existing, delta);
      } else {
        cur->insert_or_assign(leaf, std::move(delta));
      }
    } else if (value.is_array()) {
      toml::array arr;
      if (auto res = appendJsonToTomlArray(value, arr); !res) {
        return res;
      }
      cur->insert_or_assign(leaf, std::move(arr));
    } else if (value.is_boolean()) {
      cur->insert_or_assign(leaf, value.get<bool>());
    } else if (value.is_number_integer()) {
      cur->insert_or_assign(leaf, value.get<std::int64_t>());
    } else if (value.is_number_unsigned()) {
      cur->insert_or_assign(leaf, static_cast<std::int64_t>(value.get<std::uint64_t>()));
    } else if (value.is_number_float()) {
      cur->insert_or_assign(leaf, value.get<double>());
    } else if (value.is_string()) {
      cur->insert_or_assign(leaf, value.get<std::string>());
    } else {
      return std::unexpected("unsupported value type for key '" + std::string(key) + "'");
    }
    return {};
  }

  void unsetTomlDotted(toml::table& table, const std::vector<std::string>& parts, std::size_t index) {
    const auto& part = parts[index];
    if (index + 1 == parts.size()) {
      table.erase(part);
      return;
    }
    if (auto* child = table[part].as_table()) {
      unsetTomlDotted(*child, parts, index + 1);
      if (child->empty()) {
        table.erase(part);
      }
    }
  }

} // namespace noctalia::config
