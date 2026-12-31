#pragma once

#include "config/schema/diagnostics.h"
#include "config/schema/field.h"
#include "config/toml.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <vector>

namespace pollen::desktop::config::schema {

  // Populate `out` from `tbl` by running every field's reader. Absent keys leave
  // the struct default. Replaces a hand-written parseConfigTable section.
  template <typename Struct>
  void readInto(
      const toml::table& tbl, Struct& out, const Schema<Struct>& schema, std::string_view parentPath, Diagnostics& diag
  ) {
    for (const auto& f : schema) {
      f.read(tbl, out, parentPath, diag);
    }
  }

  // Serialize `in` into a fresh table by running every field's writer, in schema
  // order. Replaces a hand-written config_export::serialize section.
  template <typename Struct> toml::table writeTable(const Struct& in, const Schema<Struct>& schema) {
    toml::table tbl;
    for (const auto& f : schema) {
      f.write(tbl, in);
    }
    return tbl;
  }

  // Serialize only the field named `key`; the table is empty when the schema has no such field or the
  // field does not emit (e.g. an unset optional).
  template <typename Struct>
  toml::table writeField(const Struct& in, const Schema<Struct>& schema, std::string_view key) {
    toml::table tbl;
    if (const auto it = std::ranges::find(schema, key, &Field<Struct>::key); it != schema.end()) {
      it->write(tbl, in);
    }
    return tbl;
  }

  // Append dotted paths of keys in `tbl` that no field in `schema` recognizes,
  // recursing through fields that carry a child-validator (sub-tables).
  template <typename Struct>
  void collectUnknownKeys(
      const toml::table& tbl, const Schema<Struct>& schema, std::string_view parentPath,
      std::vector<std::string>& unknown
  ) {
    std::unordered_set<std::string_view> known;
    known.reserve(schema.size());
    for (const auto& f : schema) {
      known.insert(f.key);
    }
    for (const auto& [key, node] : tbl) {
      (void)node;
      if (!known.contains(key.str())) {
        unknown.push_back(joinPath(parentPath, key.str()));
      }
    }
    for (const auto& f : schema) {
      if (f.findUnknown) {
        f.findUnknown(tbl, parentPath, unknown);
      }
    }
  }

  // Append every key of `schema` with what it accepts. Tables contribute the keys inside them.
  template <typename Struct>
  void describeKeys(
      const toml::table& defaults, const Schema<Struct>& schema, std::string_view parentPath,
      std::vector<DescribedKey>& out
  ) {
    for (const auto& f : schema) {
      if (f.describe) {
        f.describe(defaults, parentPath, out);
      } else if (!f.key.empty()) {
        out.push_back({joinPath(parentPath, f.key), f.constraint});
      }
    }
  }

  // Dynamic `[parent.<name>]` sub-tables read into a vector<Elem>. The map key
  // seeds each element's identity (setName); writing keys the sub-table by that
  // identity (getName) and skips empty-identity elements. The parent key is
  // emitted only when the vector is non-empty (matching the legacy guard).
  // readSkipEmptyName drops empty-identity elements on read (e.g. battery.device).
  template <typename Parent, typename Elem>
  Field<Parent> namedMap(
      std::vector<Elem> Parent::* member, std::string_view key, const Schema<Elem>& subSchema,
      const std::function<void(Elem&, std::string_view name)>& setName,
      const std::function<std::string(const Elem&)>& getName, bool readSkipEmptyName = false
  ) {
    return Field<Parent>{
        key,
        [member, key, &subSchema, setName, getName,
         readSkipEmptyName](const toml::table& tbl, Parent& out, std::string_view parentPath, Diagnostics& diag) {
          const auto* map = tbl[key].as_table();
          if (map == nullptr) {
            warnWrongType(tbl, key, parentPath, diag, "a table");
            return;
          }
          for (const auto& [name, node] : *map) {
            const auto* sub = node.as_table();
            if (sub == nullptr) {
              warnWrongType(diag, joinPath(joinPath(parentPath, key), name.str()), node, "a table");
              continue;
            }
            Elem elem{};
            setName(elem, name.str());
            readInto(*sub, elem, subSchema, joinPath(joinPath(parentPath, key), name.str()), diag);
            if (readSkipEmptyName && getName(elem).empty()) {
              continue;
            }
            (out.*member).push_back(std::move(elem));
          }
        },
        [member, key, &subSchema, getName](toml::table& tbl, const Parent& in) {
          if ((in.*member).empty()) {
            return;
          }
          toml::table map;
          for (const auto& elem : in.*member) {
            const std::string name = getName(elem);
            if (name.empty()) {
              continue;
            }
            map.insert_or_assign(name, writeTable(elem, subSchema));
          }
          tbl.insert_or_assign(key, std::move(map));
        },
        [key, &subSchema](const toml::table& tbl, std::string_view parentPath, std::vector<std::string>& unknown) {
          if (const auto* map = tbl[key].as_table()) {
            for (const auto& [name, node] : *map) {
              if (const auto* sub = node.as_table()) {
                collectUnknownKeys(*sub, subSchema, joinPath(joinPath(parentPath, key), name.str()), unknown);
              }
            }
          }
        },
        {},
        [key, &subSchema](const toml::table& tbl, std::string_view parentPath, std::vector<DescribedKey>& out) {
          if (const auto* map = tbl[key].as_table()) {
            for (const auto& [name, node] : *map) {
              if (const auto* sub = node.as_table()) {
                describeKeys(*sub, subSchema, joinPath(joinPath(parentPath, key), name.str()), out);
              }
            }
          }
        },
    };
  }

  // Array-of-tables read into a vector<Elem>.
  // On read the vector is cleared then filled with
  // elements that pass `keep`; on write only `keep` elements are emitted. The
  // array key is written even when empty, unless the optional member is unset.
  template <typename Parent, typename Elem, typename Storage>
  Field<Parent> arrayOf(
      Storage Parent::* member, std::string_view key, const Schema<Elem>& subSchema,
      const std::function<bool(const Elem&)>& keep
  ) {
    return Field<Parent>{
        key,
        [member, key, &subSchema,
         keep](const toml::table& tbl, Parent& out, std::string_view parentPath, Diagnostics& diag) {
          const auto* arr = tbl[key].as_array();
          if (arr == nullptr) {
            warnWrongType(tbl, key, parentPath, diag, "an array of tables");
            return;
          }
          std::vector<Elem> elements;
          elements.reserve(arr->size());
          std::size_t index = 0;
          for (const auto& node : *arr) {
            const auto* sub = node.as_table();
            if (sub == nullptr) {
              warnWrongType(diag, joinPath(parentPath, key) + '[' + std::to_string(index++) + ']', node, "a table");
              continue;
            }
            ++index;
            Elem elem{};
            readInto(*sub, elem, subSchema, joinPath(parentPath, key), diag);
            if (keep(elem)) {
              elements.push_back(std::move(elem));
            }
          }
          out.*member = std::move(elements);
        },
        [member, key, &subSchema, keep](toml::table& tbl, const Parent& in) {
          std::span<const Elem> elements;
          if constexpr (std::is_same_v<Storage, std::optional<std::vector<Elem>>>) {
            if (!(in.*member)) {
              return;
            }
            elements = *(in.*member);
          } else {
            elements = in.*member;
          }
          toml::array arr;
          for (const auto& elem : elements) {
            if (!keep(elem)) {
              continue;
            }
            arr.push_back(writeTable(elem, subSchema));
          }
          tbl.insert_or_assign(key, std::move(arr));
        },
        [key, &subSchema](const toml::table& tbl, std::string_view parentPath, std::vector<std::string>& unknown) {
          if (const auto* arr = tbl[key].as_array()) {
            for (const auto& node : *arr) {
              if (const auto* sub = node.as_table()) {
                collectUnknownKeys(*sub, subSchema, joinPath(parentPath, key), unknown);
              }
            }
          }
        },
    };
  }

  // Nested struct under a fixed key (e.g. shell.panel). Reads/writes via the
  // sub-schema and recurses for unknown-key detection.
  template <typename Struct, typename Sub, typename Projection>
  Field<Struct> projectedTable(Projection member, std::string_view key, const Schema<Sub>& subSchema) {
    return Field<Struct>{
        key,
        [member, key, &subSchema](const toml::table& tbl, Struct& out, std::string_view parentPath, Diagnostics& diag) {
          if (const auto* sub = tbl[key].as_table()) {
            readInto(*sub, std::invoke(member, out), subSchema, joinPath(parentPath, key), diag);
          } else {
            warnWrongType(tbl, key, parentPath, diag, "a table");
          }
        },
        [member, key, &subSchema](toml::table& tbl, const Struct& in) {
          tbl.insert_or_assign(key, writeTable(std::invoke(member, in), subSchema));
        },
        [key, &subSchema](const toml::table& tbl, std::string_view parentPath, std::vector<std::string>& unknown) {
          if (const auto* sub = tbl[key].as_table()) {
            collectUnknownKeys(*sub, subSchema, joinPath(parentPath, key), unknown);
          }
        },
        {},
        [key, &subSchema](const toml::table& tbl, std::string_view parentPath, std::vector<DescribedKey>& out) {
          static const toml::table none;
          const auto* sub = tbl[key].as_table();
          describeKeys(sub ? *sub : none, subSchema, joinPath(parentPath, key), out);
        },
    };
  }

  template <typename Struct, typename Sub>
  Field<Struct> subTable(Sub Struct::* member, std::string_view key, const Schema<Sub>& subSchema) {
    return projectedTable<Struct>(member, key, subSchema);
  }

  // A nested table whose fields live directly on the parent struct.
  template <typename Struct> Field<Struct> subTable(std::string_view key, const Schema<Struct>& subSchema) {
    return projectedTable<Struct>(std::identity{}, key, subSchema);
  }

} // namespace pollen::desktop::config::schema
