#pragma once

#include "render/text/text_font.h"
#include "scripting/ui/ui_tree.h"
#include "ui/controls/image.h"
#include "ui/palette.h"

#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Typed reads of a declarative UI tree node's props.
namespace ui {

  inline constexpr float kDegreesToRadians = std::numbers::pi_v<float> / 180.0F;

  // The prop's value, or null when it is absent or has another type.
  const double* numProp(const UiTreeNode& node, const char* key);
  const std::string* strProp(const UiTreeNode& node, const char* key);
  const bool* boolProp(const UiTreeNode& node, const char* key);
  const std::vector<double>* arrayProp(const UiTreeNode& node, const char* key);
  const std::vector<std::string>* strArrayProp(const UiTreeNode& node, const char* key);
  const std::vector<UiOption>* optionProp(const UiTreeNode& node, const char* key);
  // An inline sub-control node (a button's object form of `glyph`).
  const UiTreeNode* nodeProp(const UiTreeNode& node, const char* key);

  // A callback prop with an empty name counts as unset. Callback wiring is
  // change-detected against the slot's empty-string default, so an empty
  // name would never wire a handler, but it WOULD create a wrapper that
  // swallows clicks/hover meant for ancestors and sits in tab order dead.
  const std::string* callbackProp(const UiTreeNode& node, const char* key);

  // A present-but-mistyped
  // optional prop falls back to its default, but never silently.
  void warnMistypedOptionalProp(const UiTreeNode& node, const char* key, const char* expected);

  // Role token ("primary", "on_surface", …) with an optional alpha suffix
  // ("primary/0.6" → the role at 60% alpha, resolved live against the palette),
  // or hex ("#rrggbb[aa]"). Alpha is 0.0–1.0; hex carries its own alpha byte.
  std::optional<ColorSpec> parseColor(const UiTreeNode& node, const char* key);

  // The `fit` token. `control` names the control in the warning about an unknown one.
  std::optional<ImageFit> parseImageFit(const UiTreeNode& node, std::string_view control);

  // The node's `font` over the host's text defaults, scaled for its surface.
  TextFont fontProp(const UiTreeNode& desired, TextFont font, float scale);

} // namespace ui
