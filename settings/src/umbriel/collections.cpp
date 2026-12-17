#include "umbriel/document.h"
#include "util/string_utils.h"

#include <algorithm>
#include <set>
#include <sstream>

namespace pollen::umbriel {
  namespace {
    void describe(const toml::table& row, Record::Details& details, const std::string& prefix = {}) {
      for (const auto& [key, node] : row) {
        const auto path = prefix + std::string(key.str());
        if (const auto* child = node.as_table()) {
          describe(*child, details, path + ".");
        } else if (const auto* text = node.as_string()) {
          details.emplace_back(path, text->get());
        } else {
          std::ostringstream value;
          node.visit([&](const auto& item) { value << item; });
          details.emplace_back(path, value.str());
        }
      }
    }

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
  } // namespace

  Result readCollections(Collections& collections, const toml::table& document, const toml::table& active) {
    collections = defaultCollections();
    for (auto& [page, group] : collections) {
      auto path = group.path();
      std::set<std::string> selectors;
      std::vector<const toml::table*> seen;
      for (const auto* source : {&active, &document}) {
        const bool inherited = source == &active;
        auto node = source->at_path(path);
        if (!node) {
          continue;
        }
        if (!node.is_array()) {
          return std::unexpected("Expected a list for " + page);
        }
        std::size_t index = 0;
        for (const auto& item : *node.as_array()) {
          const auto* row = item.as_table();
          if (!row) {
            return std::unexpected("Expected a table in " + page);
          }
          const bool valid = validSelector(page, *row, selectors);
          // A matcher alone isn't an identity. Multiple rules can apply different effects in sequence.
          if (!inherited
              && (!valid || std::ranges::any_of(seen, [&](const auto* previous) { return *previous == *row; }))) {
            return std::unexpected("Duplicate or invalid entry in " + page);
          }
          seen.push_back(row);
          Record record;
          if (inherited) {
            describe(*row, record.inherited.emplace());
          } else {
            record.source = index++;
          }
          for (const auto& field : settings()) {
            if (field.page != page) {
              continue;
            }
            auto key = std::string_view(field.id).substr(path.size() + 3);
            // Unsupported values still appear verbatim in read-only details.
            if (auto result = readField(*row, key, field, record.fields); !result && !inherited) {
              return result;
            }
          }
          group.entries.push_back(std::move(record));
        }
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
        if (record.inherited || (!record.source && record.fields.empty())) {
          continue;
        }
        toml::table row;
        if (record.source) {
          if (!original || *record.source >= original->size()) {
            return std::unexpected("Missing source for " + page);
          }
          row = *original->at(*record.source).as_table();
        }
        for (const auto& field : settings()) {
          if (field.page != page) {
            continue;
          }
          auto key = std::string_view(field.id).substr(path.size() + 3);
          if (auto result = writeField(row, key, field, record.fields); !result) {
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
