#pragma once

#include "backends/desktop/schema.h"
#include "backends/umbriel/schema.h"
#include "test_check.h"

#include <cstdio>
#include <fstream>
#include <print>

namespace pollen {
  // The desktop settings these tests use. The values are examples and need not match the real defaults.
  inline nlohmann::json desktopSchema() {
    return nlohmann::json::parse(R"({
      "bar.center": {"default": ["clock"]},
      "bar.font.weight": {"default": 500, "min": 100, "max": 1000},
      "bar.margin_ends": {"default": 100, "min": 0, "max": 4096, "percent_max": 49},
      "bar.show_tooltip": {"default": true},
      "bar.start": {"default": ["launcher", "wallpaper", "workspaces"]},
      "bar.thickness": {"default": 34, "min": 10, "max": 120},
      "keybinds.rename": {"default": ["F2"]},
      "keybinds.save": {"default": ["Ctrl+s"]},
      "nightlight.temperature_day": {"default": 6500, "min": 4000, "max": 7500},
      "nightlight.temperature_night": {"default": 4000, "min": 2000, "max": 6500},
      "notification.history_retention_hours": {"default": 0, "min": 0, "max": 8760},
      "notification.scale": {"default": 1.0, "min": 0.5, "max": 2.5},
      "shell.corner_radius_scale": {"default": 1.0, "min": 0, "max": 2},
      "shell.font.size": {"default": 10.0, "min": 8, "max": 18},
      "shell.material.background_opacity": {"default": 1.0, "min": 0, "max": 1},
      "shell.panel.control_center_placement": {"default": "attached", "values": ["attached", "floating"]},
      "wallpaper.transition": {
        "default": ["fade", "wipe", "disc", "stripes", "zoom", "honeycomb", "vortex", "pixel", "diamond", "golden",
                    "melt", "crt"],
        "values": ["crt", "diamond", "disc", "fade", "golden", "honeycomb", "melt", "pixel", "stripes", "vortex",
                   "wipe", "zoom"]
      },
      "wallpaper.transition_duration": {"default": 1500, "min": 100, "max": 30000}
    })");
  }

  // Saved from `umbriel config schema --json`.
  inline nlohmann::json umbrielSchema() {
    std::ifstream file(POLLEN_UMBRIEL_SCHEMA);
    TEST_CHECK(file.good());
    return nlohmann::json::parse(file).at("options");
  }

  // Call before creating a Model.
  inline void loadDesktopSchema() { desktop::applySchema(desktopSchema()); }
  inline void loadSchemas() {
    loadDesktopSchema();
    const auto unknown = umbriel::applySchema(umbrielSchema());
    for (const auto& id : unknown) {
      std::println(stderr, "{} does not match Umbriel", id);
    }
    TEST_CHECK(unknown.empty());
  }
} // namespace pollen
