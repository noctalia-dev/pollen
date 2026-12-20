#include "render/text/font_family.h"

#include "util/string_utils.h"

namespace text {

  std::string resolveFontFamily(std::string_view configured) {
    std::string family = StringUtils::trim(configured);
    return family.empty() ? "sans-serif" : family;
  }

} // namespace text
