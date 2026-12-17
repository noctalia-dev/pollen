#pragma once

#include "umbriel/store.h"

namespace pollen::umbriel {
  using ReadValue = std::expected<std::optional<ConfigValue>, std::string>;
  ReadValue readValue(const toml::table& document, std::string_view path, const Setting& field);
  void patch(toml::table& table, std::string_view path, const std::optional<ConfigValue>& value);

  Result readField(const toml::table& row, std::string_view key, const Setting& field, Values& fields);
  Result writeField(toml::table& row, std::string_view key, const Setting& field, const Values& fields);

  Result readBindings(
      BindingStore& bindings, const toml::table& document, const toml::table& packaged, std::string_view modifier
  );
  void writeBindings(const BindingStore& bindings, toml::table& document, const toml::table& packaged);
  Result readCollections(Collections& collections, const toml::table& document, const toml::table& packaged);
  Result writeCollections(const Collections& collections, toml::table& document);
  Result readOutputs(Model& model, const toml::table& document, const toml::table& packaged);
  Result writeOutputs(const Model& model, toml::table& document);
} // namespace pollen::umbriel
