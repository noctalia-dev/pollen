#pragma once

#include "render/text/text_font.h"

#include <string_view>
#include <vector>

namespace text {

  void invalidateFontWeightCatalogCache();

  std::vector<FontWeight> availableLabelFontWeights(std::string_view fontFamily);

} // namespace text
