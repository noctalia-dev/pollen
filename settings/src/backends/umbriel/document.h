#pragma once

#include "backends/umbriel/store.h"

namespace pollen::umbriel {
  using ReadValue = std::expected<std::optional<ConfigValue>, std::string>;
  const Json& lookup(const Json& document, std::string_view key);
  const Json& atPath(const Json& document, std::string_view path);
  ReadValue readValue(const Json& document, std::string_view path, const Setting& field);
  void patch(Json& table, std::string_view path, const Json& value);
  Json encode(const ConfigValue& value);

  Result readField(const Json& row, std::string_view key, const Setting& field, Values& fields);
  Result writeField(Json& row, std::string_view key, const Setting& field, const Values& fields);

  Result readBindings(BindingStore& bindings, const Json& document, const Json& base, std::string_view modifier);
  void writeBindings(const BindingStore& bindings, Json& document, const Json& base);
  Result readCollections(Collections& collections, const Json& document, const Json& base);
  Result writeCollections(const Collections& collections, Json& document, const Json& base);
  std::vector<Monitor> readMonitors(const Json& outputs);
  Result readOutputs(Model& model, const Json& document, const Json& base, std::vector<Monitor> monitors);
  Result writeOutputs(const Model& model, const Displays& displays, Json& document);
} // namespace pollen::umbriel
