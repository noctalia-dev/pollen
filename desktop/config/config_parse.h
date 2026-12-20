#pragma once

#include "config/config_types.h"
#include "config/toml.h"

namespace pollen::desktop::config {

  // Parses a merged config table into `config`. Throws std::runtime_error on semantic errors;
  // schema diagnostics are logged (warn-and-continue) when `logSchemaDiagnostics` is set.
  void parseConfigTable(const toml::table& tbl, Config& config, bool logSummary, bool logSchemaDiagnostics = true);

} // namespace pollen::desktop::config
