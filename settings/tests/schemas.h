#pragma once

#include "backends/desktop/schema.h"
#include "backends/umbriel/schema.h"

#include <nlohmann/json.hpp>

namespace pollen {
  // The desktop settings these tests use. The values are examples and need not match the real defaults.
  inline nlohmann::json desktopSchema() {
    return nlohmann::json::parse(R"({
      "accessibility.ui_scale": {"default": 1.0, "min": 0.5, "max": 2.5},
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

  // The Umbriel settings these tests use, as in the `config-schema` reply. The values are examples and need not match
  // the real defaults. settings-umbriel-schema checks the whole catalog against the Umbriel binary.
  inline nlohmann::json umbrielSchema() {
    return nlohmann::json::parse(R"([
      {"path": "animation.duration_ms", "default": 250, "min": 1, "max": 10000},
      {"path": "animation.enabled", "default": true},
      {"path": "appearance.title_bar.buttons", "default": ["minimize", "maximize", "close"]},
      {"path": "general.lock_output", "default": ""},
      {"path": "input.cursor.size", "default": 24, "min": 1, "max": 512},
      {"path": "input.mouse.scroll_factor.vertical", "min": 0.1, "max": 10.0},
      {"path": "input.mouse.sensitivity", "default": 0.0, "min": -1.0, "max": 1.0},
      {"path": "input.touchpad.scroll_factor.horizontal", "min": 0.1, "max": 10.0},
      {"path": "input.touchpad.tap", "default": true},
      {"path": "layout.gap", "default": 8, "min": 0, "max": 100},
      {"path": "output.<name>.direct_scanout", "default": true},
      {"path": "output.<name>.enabled", "default": true},
      {"path": "output.<name>.scale", "min": 0.25, "max": 4.0},
      {"path": "output.<name>.sdr_white", "default": 203.0, "min": 80.0, "max": 1000.0},
      {"path": "window_rule[].default_scrolling_column_order", "min": -100, "max": 100},
      {"path": "window_rule[].title_bar_button_glyph_stroke", "min": -1.0, "max": 16.0}
    ])");
  }

  // Call before creating a Model.
  inline void loadDesktopSchema() { desktop::applySchema(desktopSchema()); }
  inline void loadSchemas() {
    loadDesktopSchema();
    umbriel::applySchema(umbrielSchema());
  }
} // namespace pollen
