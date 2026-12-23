#include "render/text/font_family.h"

#include "util/string_utils.h"

#include <algorithm>
#include <pango/pangocairo.h>

namespace text {

  std::string resolveFontFamily(std::string_view configured) {
    std::string family = StringUtils::trim(configured);
    return family.empty() ? "sans-serif" : family;
  }

  const std::vector<std::string>& installedFontFamilies() {
    static const auto families = [] {
      PangoFontFamily** fonts = nullptr;
      int count = 0;
      pango_font_map_list_families(pango_cairo_font_map_get_default(), &fonts, &count);
      std::vector<std::string> names;
      names.reserve(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        names.emplace_back(pango_font_family_get_name(fonts[i]));
      }
      g_free(fonts);
      std::ranges::sort(names, {}, [](const auto& name) { return StringUtils::toLower(name); });
      return names;
    }();
    return families;
  }

} // namespace text
