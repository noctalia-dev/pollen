#include "config/override_store.h"

#include "config/atomic_file.h"
#include "config/toml.h"

#include <algorithm>
#include <cstdlib>
#include <sstream>
#include <string_view>
#include <vector>

namespace pollen::desktop {
  namespace {

    using nlohmann::json;

    json tomlValueToJson(const toml::node& node);

    json tomlTableToJson(const toml::table& table) {
      json out = json::object();
      for (const auto& [key, val] : table) {
        out[std::string(key.str())] = tomlValueToJson(val);
      }
      return out;
    }

    json tomlValueToJson(const toml::node& node) {
      if (const auto* tbl = node.as_table()) {
        return tomlTableToJson(*tbl);
      }
      if (const auto* arr = node.as_array()) {
        json out = json::array();
        for (const auto& item : *arr) {
          out.push_back(tomlValueToJson(item));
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

    std::expected<void, std::string> jsonToTomlNode(const json& value, toml::array& target);

    std::expected<void, std::string> jsonToTomlTable(const json& obj, toml::table& target) {
      for (const auto& [key, val] : obj.items()) {
        if (val.is_object()) {
          toml::table child;
          if (auto res = jsonToTomlTable(val, child); !res) {
            return res;
          }
          target.insert_or_assign(key, std::move(child));
        } else if (val.is_array()) {
          toml::array arr;
          if (auto res = jsonToTomlNode(val, arr); !res) {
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

    std::expected<void, std::string> jsonToTomlNode(const json& value, toml::array& target) {
      for (const auto& item : value) {
        if (item.is_object()) {
          toml::table child;
          if (auto res = jsonToTomlTable(item, child); !res) {
            return res;
          }
          target.push_back(std::move(child));
        } else if (item.is_array()) {
          toml::array nested;
          if (auto res = jsonToTomlNode(item, nested); !res) {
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

    // Tables merge by key; arrays and scalars replace as a unit (ARCHITECTURE.md).
    void mergeObjects(json& target, const json& overlay) {
      for (const auto& [key, val] : overlay.items()) {
        if (val.is_object() && target.contains(key) && target[key].is_object()) {
          mergeObjects(target[key], val);
        } else {
          target[key] = val;
        }
      }
    }

    std::expected<std::vector<std::string>, std::string> splitDottedKey(std::string_view key) {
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

    std::expected<void, std::string> setDottedKey(json& root, std::string_view key, const json& value) {
      auto parts = splitDottedKey(key);
      if (!parts) {
        return std::unexpected(parts.error());
      }
      json* cur = &root;
      for (std::size_t i = 0; i + 1 < parts->size(); ++i) {
        const auto& part = (*parts)[i];
        if (!cur->contains(part) || !(*cur)[part].is_object()) {
          (*cur)[part] = json::object();
        }
        cur = &(*cur)[part];
      }
      const auto& leaf = parts->back();
      if (value.is_object() && cur->contains(leaf) && (*cur)[leaf].is_object()) {
        mergeObjects((*cur)[leaf], value);
      } else {
        (*cur)[leaf] = value;
      }
      return {};
    }

    bool unsetDotted(json& node, const std::vector<std::string>& parts, std::size_t index) {
      if (!node.is_object()) {
        return false;
      }
      const auto& part = parts[index];
      auto it = node.find(part);
      if (it == node.end()) {
        return false;
      }
      if (index + 1 == parts.size()) {
        node.erase(it);
        return true;
      }
      const bool removed = unsetDotted(*it, parts, index + 1);
      if (it->is_object() && it->empty()) {
        node.erase(it);
      }
      return removed;
    }

    std::expected<void, std::string> unsetDottedKey(json& root, std::string_view key) {
      auto parts = splitDottedKey(key);
      if (!parts) {
        return std::unexpected(parts.error());
      }
      unsetDotted(root, *parts, 0);
      return {};
    }

    std::expected<json, std::string> parseTomlFile(const std::filesystem::path& path) {
      try {
        const auto tbl = toml::parse_file(path.string());
        return tomlTableToJson(tbl);
      } catch (const toml::parse_error& e) {
        return std::unexpected(std::string("failed to parse ") + path.string() + ": " + std::string(e.description()));
      }
    }

    std::filesystem::path xdgPath(const char* envName, const char* fallbackSuffix) {
      if (const char* value = std::getenv(envName); value && *value) {
        return std::filesystem::path(value) / "pollen";
      }
      const char* home = std::getenv("HOME");
      const std::filesystem::path base = (home && *home) ? home : ".";
      return base / fallbackSuffix / "pollen";
    }

  } // namespace

  OverrideStore::OverrideStore(std::filesystem::path configDir, std::filesystem::path overridesPath)
      : m_configDir(std::move(configDir)), m_overridesPath(std::move(overridesPath)) {}

  OverrideStore OverrideStore::fromXdg() {
    return OverrideStore(
        xdgPath("XDG_CONFIG_HOME", ".config"), xdgPath("XDG_STATE_HOME", ".local/state") / "pollen.toml"
    );
  }

  void OverrideStore::setValidator(Validator validator) { m_validator = std::move(validator); }

  std::expected<json, std::string> OverrideStore::loadBase() const {
    json base = json::object();
    std::error_code ec;
    if (!std::filesystem::exists(m_configDir, ec) || !std::filesystem::is_directory(m_configDir, ec)) {
      return base;
    }
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(m_configDir, ec)) {
      if (entry.is_regular_file(ec) && entry.path().extension() == ".toml") {
        files.push_back(entry.path());
      }
    }
    std::ranges::sort(files);
    for (const auto& file : files) {
      auto parsed = parseTomlFile(file);
      if (!parsed) {
        return std::unexpected(parsed.error());
      }
      mergeObjects(base, *parsed);
    }
    return base;
  }

  std::expected<json, std::string> OverrideStore::loadOverrides() const {
    std::error_code ec;
    if (!std::filesystem::exists(m_overridesPath, ec)) {
      return json::object();
    }
    return parseTomlFile(m_overridesPath);
  }

  std::expected<void, std::string> OverrideStore::writeOverrides(const json& overrides) const {
    toml::table tbl;
    if (auto res = jsonToTomlTable(overrides, tbl); !res) {
      return res;
    }
    std::ostringstream oss;
    oss << tbl;
    std::string content = oss.str();
    if (!content.empty() && content.back() != '\n') {
      content.push_back('\n');
    }
    if (!writeTextFileAtomic(m_overridesPath, content)) {
      return std::unexpected("failed to write overrides file: " + m_overridesPath.string());
    }
    return {};
  }

  std::expected<json, std::string> OverrideStore::reload() {
    auto base = loadBase();
    if (!base) {
      return std::unexpected(base.error());
    }
    auto overrides = loadOverrides();
    if (!overrides) {
      return std::unexpected(overrides.error());
    }
    json effective = *base;
    mergeObjects(effective, *overrides);
    if (m_validator) {
      if (auto valid = m_validator(effective); !valid) {
        return std::unexpected(valid.error());
      }
    }
    m_base = std::move(*base);
    m_overrides = std::move(*overrides);
    m_effective = std::move(effective);
    return json{{"effective", m_effective}};
  }

  json OverrideStore::dump() const {
    return json{
        {"base", m_base},
        {"overrides", m_overrides},
        {"effective", m_effective},
        {"overrides_path", m_overridesPath.string()},
    };
  }

  std::expected<json, std::string> OverrideStore::applyBatch(const json& set, const json& unset, bool unsetAll) {
    json nextOverrides = unsetAll ? json::object() : m_overrides;
    if (!unset.is_null()) {
      if (!unset.is_array()) {
        return std::unexpected("'unset' must be an array of strings");
      }
      for (const auto& item : unset) {
        if (!item.is_string()) {
          return std::unexpected("'unset' entries must be strings");
        }
        if (auto res = unsetDottedKey(nextOverrides, item.get_ref<const std::string&>()); !res) {
          return std::unexpected(res.error());
        }
      }
    }
    if (!set.is_null()) {
      if (!set.is_object()) {
        return std::unexpected("'set' must be an object");
      }
      for (const auto& [key, value] : set.items()) {
        if (auto res = setDottedKey(nextOverrides, key, value); !res) {
          return std::unexpected(res.error());
        }
      }
    }
    // Validate TOML serializability before touching disk or mutating in-memory state.
    toml::table checkTbl;
    if (auto res = jsonToTomlTable(nextOverrides, checkTbl); !res) {
      return std::unexpected(res.error());
    }
    json nextEffective = m_base;
    mergeObjects(nextEffective, nextOverrides);
    if (m_validator) {
      if (auto valid = m_validator(nextEffective); !valid) {
        return std::unexpected(valid.error());
      }
    }
    if (auto res = writeOverrides(nextOverrides); !res) {
      return std::unexpected(res.error());
    }
    m_overrides = std::move(nextOverrides);
    m_effective = std::move(nextEffective);
    return json{{"overrides", m_overrides}, {"effective", m_effective}};
  }

} // namespace pollen::desktop
