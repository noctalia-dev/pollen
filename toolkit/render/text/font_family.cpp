#include "render/text/font_family.h"

#include "util/string_utils.h"

#include <algorithm>
#include <pango/pangocairo.h>

namespace text {

  std::string resolveFontFamily(std::string_view configured, FontRole role) {
    std::string family = StringUtils::trim(configured);
    if (family.empty()) {
      return role == FontRole::Monospace ? "monospace" : "sans-serif";
    }
    // A missing configured face must not turn aligned text into proportional text.
    if (role == FontRole::Monospace && g_ascii_strcasecmp(family.c_str(), "monospace") != 0) {
      family += ",monospace";
    }
    return family;
  }

  const std::vector<std::string>& installedFontFamilies(FontRole role) {
    struct Families {
      std::vector<std::string> all, monospace;
    };
    static const auto families = [] {
      PangoFontFamily** fonts = nullptr;
      int count = 0;
      pango_font_map_list_families(pango_cairo_font_map_get_default(), &fonts, &count);
      Families names;
      names.all.reserve(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        const auto* name = pango_font_family_get_name(fonts[i]);
        names.all.emplace_back(name);
        if (pango_font_family_is_monospace(fonts[i]) && g_ascii_strcasecmp(name, "monospace") != 0) {
          names.monospace.emplace_back(name);
        }
      }
      g_free(fonts);
      auto folded = [](const auto& name) { return StringUtils::toLower(name); };
      std::ranges::sort(names.all, {}, folded);
      std::ranges::sort(names.monospace, {}, folded);
      return names;
    }();
    return role == FontRole::Monospace ? families.monospace : families.all;
  }

} // namespace text
