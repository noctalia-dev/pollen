#include "backends/umbriel/document.h"

namespace pollen::umbriel {
  namespace {
    Result readRows(std::vector<Record>& entries, const std::string& page, std::string_view path, const Json& rows) {
      if (rows.is_null()) {
        return {};
      }
      if (!rows.is_array()) {
        return std::unexpected("Expected a list for " + page);
      }
      for (const auto& row : rows) {
        if (!row.is_object()) {
          return std::unexpected("Expected a table in " + page);
        }
        auto& record = entries.emplace_back();
        record.source = entries.size() - 1;
        for (const auto& field : settings()) {
          if (field.page == page) {
            const auto key = std::string_view(field.id).substr(path.size() + 3);
            if (auto result = readField(row, key, field, record.fields); !result) {
              return result;
            }
          }
        }
      }
      return {};
    }
  } // namespace

  Result readCollections(Collections& collections, const Json& document, const Json& base) {
    collections = defaultCollections();
    for (auto& [page, group] : collections) {
      const auto& path = group.path;
      if (auto result = readRows(group.inherited, page, path, atPath(base, path)); !result) {
        return result;
      }
      const auto& local = atPath(document, path);
      group.overridden = !local.is_null();
      if (!group.overridden) {
        group.entries = group.inherited;
      } else if (auto result = readRows(group.entries, page, path, local); !result) {
        return result;
      }
    }
    return {};
  }

  Result writeCollections(const Collections& collections, Json& document, const Json& base) {
    for (const auto& [page, group] : collections) {
      const auto& path = group.path;
      if (!group.changed()) {
        patch(document, path, nullptr);
        continue;
      }
      // Overrides replace the entire ordered array, including when its last row was removed.
      const auto& original = atPath(group.overridden ? document : base, path);
      auto rows = Json::array();
      for (const auto& record : group.entries) {
        if (!record.source && record.fields.empty()) {
          continue;
        }
        auto row = Json::object();
        if (record.source) {
          if (!original.is_array() || *record.source >= original.size()) {
            return std::unexpected("Missing source for " + page);
          }
          row = original.at(*record.source);
        }
        for (const auto& field : settings()) {
          if (field.page == page) {
            const auto key = std::string_view(field.id).substr(path.size() + 3);
            if (auto result = writeField(row, key, field, record.fields); !result) {
              return result;
            }
          }
        }
        rows.push_back(std::move(row));
      }
      // An added row that is still empty changes nothing. Writing the rest would detach the list from the base config.
      const bool untouched = !group.overridden && rows == original;
      patch(document, path, untouched || (rows.empty() && group.inherited.empty()) ? Json(nullptr) : rows);
    }
    return {};
  }
} // namespace pollen::umbriel
