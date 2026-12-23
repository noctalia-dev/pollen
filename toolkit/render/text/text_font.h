#pragma once

#include <string>

enum class FontWeight : int {
  Thin = 100,
  UltraLight = 200,
  Light = 300,
  SemiLight = 350,
  Book = 380,
  Normal = 400,
  Medium = 500,
  SemiBold = 600,
  Bold = 700,
  UltraBold = 800,
  Heavy = 900,
  UltraHeavy = 1000,
};

// Selects and sizes the face of a run of text. Defaults are plain body text, so callers name only what differs.
struct TextFont {
  float size = 14.0F; // logical px, before the surface's text scale
  FontWeight weight = FontWeight::Normal;
  std::string family; // empty = the renderer's family (RenderContext::setTextFontFamily)
  bool italic = false;
  std::string features; // OpenType features in Pango's font-features syntax, e.g. "tnum"

  [[nodiscard]] TextFont sized(float px) const {
    TextFont font = *this;
    font.size = px;
    return font;
  }
  [[nodiscard]] TextFont weighted(FontWeight value) const {
    TextFont font = *this;
    font.weight = value;
    return font;
  }

  bool operator==(const TextFont&) const = default;
};
