#pragma once

#include "backends/config_document.h"
#include "backends/umbriel/store.h"

namespace pollen::umbriel {
  using ReadValue = std::expected<std::optional<ConfigValue>, std::string>;
  ReadValue readValue(const Json& document, std::string_view path, const Setting& field);
  Result changes(
      const Json& before, const Json& after, const Json& current, Json& set, Json& unset, const std::string& path = {}
  );

  Result readField(const Json& row, std::string_view key, const Setting& field, Values& fields);
  Result writeField(Json& row, std::string_view key, const Setting& field, const Values& fields);

  Result readKeybinds(KeybindStore& keybinds, const Json& document, const Json& base, std::string_view modifier);
  void writeKeybinds(const KeybindStore& keybinds, Json& document, const Json& base);
  Result readCollections(Collections& collections, const Json& document, const Json& base);
  Result writeCollections(const Collections& collections, Json& document, const Json& base);
  std::vector<Monitor> readMonitors(const Json& outputs);
  Result readOutputs(Model& model, const Json& document, const Json& base, std::vector<Monitor> monitors);
  Result writeOutputs(const Model& model, const Displays& displays, Json& document);
} // namespace pollen::umbriel
