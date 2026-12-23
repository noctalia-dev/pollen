#pragma once

#include <string_view>

struct wl_output;

struct PanelOpenRequest {
  wl_output* output = nullptr;
  float anchorX = 0.0F;
  float anchorY = 0.0F;
  bool hasExplicitAnchor = false;
  bool hasAnchorPosition = false;
  std::string_view context;
  std::string_view sourceBarName;
};
