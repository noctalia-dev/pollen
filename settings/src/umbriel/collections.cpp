#include "umbriel/document.h"
#include "util/string_utils.h"

#include <algorithm>
#include <set>

namespace pollen::umbriel {
  namespace {
    bool validSelector(std::string_view page, const toml::table& row, std::set<std::string>& selectors) {
      const auto name = row["name"].value_or(std::string{});
      if (page == "devices") {
        return !name.empty() && selectors.insert(name).second;
      }
      if (page == "scratchpads") {
        return !name.empty() && name != "default" && selectors.insert(name).second;
      }
      if (page != "workspace-rules") {
        return true;
      }
      if (auto index = row["index"].value<int>()) {
        return name.empty()
            && !row.contains("home_output")
            && !row.contains("persistent")
            && !row.contains("order")
            && selectors
                   .insert(
                       "index:"
                       + StringUtils::toLower(row["output"].value_or(std::string{}))
                       + "#"
                       + std::to_string(*index)
                   )
                   .second;
      }
      return !name.empty() && !row.contains("output") && selectors.insert("name:" + name).second;
    }

    Result readRows(
        std::vector<Record>& entries, const std::string& page, std::string_view path, const toml::table& document,
        std::set<std::string>& selectors
    ) {
      auto node = document.at_path(path);
      if (!node) {
        return {};
      }
      if (!node.is_array()) {
        return std::unexpected("Expected a list for " + page);
      }
      std::vector<const toml::table*> seen;
      for (const auto& item : *node.as_array()) {
        const auto* row = item.as_table();
        if (!row) {
          return std::unexpected("Expected a table in " + page);
        }
        if (!validSelector(page, *row, selectors)
            || std::ranges::any_of(seen, [&](const auto* previous) { return *previous == *row; })) {
          return std::unexpected("Duplicate or invalid entry in " + page);
        }
        seen.push_back(row);
        auto& record = entries.emplace_back();
        for (const auto& field : settings()) {
          if (field.page == page) {
            auto key = std::string_view(field.id).substr(path.size() + 3);
            if (auto result = readField(*row, key, field, record.fields); !result) {
              return result;
            }
          }
        }
      }
      return {};
    }

    // Only pair unambiguous rules. A sequence of rules with the same match can have different effects.
    std::optional<std::size_t>
    matchingRule(const toml::node_view<const toml::node>& rules, const toml::node_view<const toml::node>& match) {
      std::optional<std::size_t> index;
      if (const auto* rows = rules.as_array()) {
        for (std::size_t i = 0; i < rows->size(); ++i) {
          if (rules[i]["match"] == match) {
            if (index) {
              return {};
            }
            index = i;
          }
        }
      }
      return index;
    }

    Values ruleEdits(const Record& record) {
      Values edits;
      for (const auto& [key, value] : record.fields) {
        if (key.contains("[].match.") || !record.defaults->contains(key) || record.defaults->at(key) != value) {
          edits.emplace(key, value);
        }
      }
      // Position and size each describe one effect. Keep the other coordinates when one changes.
      for (std::string_view prefix :
           {"window_rule[].default_position.", "window_rule[].default_floating_size.",
            "window_rule[].default_floating_size_px."}) {
        if (std::ranges::any_of(edits, [&](const auto& pair) { return pair.first.starts_with(prefix); })) {
          for (const auto& [key, value] : record.fields) {
            if (key.starts_with(prefix)) {
              edits.emplace(key, value);
            }
          }
        }
      }
      return edits;
    }
  } // namespace

  Result readCollections(Collections& collections, const toml::table& document, const toml::table& packaged) {
    collections = defaultCollections();
    for (auto& [page, group] : collections) {
      auto path = group.path();
      std::set<std::string> selectors;
      std::vector<Record> defaults, local;
      if (auto result = readRows(defaults, page, path, packaged, selectors); !result) {
        return result;
      }
      if (auto result = readRows(local, page, path, document, selectors); !result) {
        return result;
      }
      for (std::size_t i = 0; i < defaults.size(); ++i) {
        auto& record = defaults[i];
        if (page == "rules" || page == "layers") {
          const auto rules = packaged.at_path(path);
          const auto match = rules[i]["match"];
          auto index = matchingRule(document.at_path(path), match);
          if (index && matchingRule(rules, match) == i) {
            auto& saved = local[*index];
            saved.defaults = std::move(record.fields);
            saved.fields.insert(saved.defaults->begin(), saved.defaults->end());
            continue;
          }
        }
        record.defaults = record.fields;
        group.entries.push_back(std::move(record));
      }
      // Preserve the order of the saved layer, including overrides interleaved with custom rules.
      if (!local.empty()) {
        group.selected = group.entries.size();
      }
      for (std::size_t i = 0; i < local.size(); ++i) {
        local[i].source = i;
        group.entries.push_back(std::move(local[i]));
      }
    }
    return {};
  }

  Result writeCollections(const Collections& collections, toml::table& document) {
    for (const auto& [page, group] : collections) {
      auto path = group.path();
      auto* original = document.at_path(path).as_array();
      toml::array rows;
      std::set<std::string> selectors;
      for (const auto& record : group.entries) {
        if (!record.persisted()) {
          continue;
        }
        toml::table row;
        if (record.source) {
          if (!original || *record.source >= original->size()) {
            return std::unexpected("Missing source for " + page);
          }
          row = *original->at(*record.source).as_table();
          // A saved rule can have effects that the editor does not expose. Preserve it on unrelated edits.
          if (record.defaults && record.fields == *record.defaults) {
            rows.push_back(std::move(row));
            continue;
          }
        }
        const auto edits = record.defaults ? ruleEdits(record) : record.fields;
        for (const auto& field : settings()) {
          if (field.page != page) {
            continue;
          }
          auto key = std::string_view(field.id).substr(path.size() + 3);
          if (auto result = writeField(row, key, field, edits); !result) {
            return result;
          }
        }
        if (!validSelector(page, row, selectors)) {
          return std::unexpected("Invalid or missing selector in " + page);
        }
        rows.push_back(std::move(row));
      }
      if (rows.empty() && (!original || original->empty())) {
        continue;
      }
      if (rows.empty()) {
        patch(document, path, {});
      } else if (page == "devices") {
        auto& table = *document.insert("input", toml::table{}).first->second.as_table();
        table.insert_or_assign("device", std::move(rows));
      } else {
        document.insert_or_assign(path, std::move(rows));
      }
    }
    return {};
  }
} // namespace pollen::umbriel
