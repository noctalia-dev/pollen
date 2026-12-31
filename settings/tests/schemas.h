#pragma once

#include "backends/desktop/schema.h"
#include "backends/umbriel/schema.h"
#include "test_check.h"

#include <cstdio>
#include <fstream>

namespace pollen {
  // What pollen-desktop and Umbriel publish about their settings, for tests that run without them. desktop-ipc-config
  // keeps the first file equal to the real thing. The second is `umbriel config schema --json`.
  inline nlohmann::json savedSchema(const char* path) {
    std::ifstream file(path);
    TEST_CHECK(file.good());
    return nlohmann::json::parse(file);
  }
  inline nlohmann::json desktopSchema() { return savedSchema(POLLEN_DESKTOP_SCHEMA); }
  inline nlohmann::json umbrielSchema() { return savedSchema(POLLEN_UMBRIEL_SCHEMA).at("options"); }

  // Every setting in the catalog has to be a real config key. Call before creating a Model.
  inline void loadDesktopSchema() { TEST_CHECK(desktop::applySchema(desktopSchema()).empty()); }
  inline void loadSchemas() {
    loadDesktopSchema();
    const auto unknown = umbriel::applySchema(umbrielSchema());
    for (const auto& id : unknown) {
      std::fprintf(stderr, "%s does not match Umbriel\n", id.c_str());
    }
    TEST_CHECK(unknown.empty());
  }
} // namespace pollen
