#pragma once

#include "backends/desktop/schema.h"
#include "test_check.h"

#include <fstream>

namespace pollen {
  // What pollen-desktop publishes about its settings, for tests that run without it. desktop-ipc-config keeps the file
  // equal to the real thing.
  inline nlohmann::json desktopSchema() {
    std::ifstream file(POLLEN_DESKTOP_SCHEMA);
    TEST_CHECK(file.good());
    return nlohmann::json::parse(file);
  }

  // Every desktop setting in the catalog has to be a real config key. Call before creating a Model.
  inline void loadDesktopSchema() { TEST_CHECK(desktop::applySchema(desktopSchema()).empty()); }
} // namespace pollen
