#include "render/text/font_family.h"

#include "render/text/font_registry.h"
#include "render/text/pango_font.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

namespace text {

  NamedFont parseFontName(const std::string& name) {
    g_autoptr(PangoFontDescription) desc = pango_font_description_from_string(name.c_str());
    NamedFont font;
    if (const char* family = pango_font_description_get_family(desc)) {
      font.family = StringUtils::trim(family);
    }
    const double size = static_cast<double>(pango_font_description_get_size(desc)) / PANGO_SCALE;
    font.pixels = static_cast<float>(pango_font_description_get_size_is_absolute(desc) ? size : pixelsFromPoints(size));
    return font;
  }

  std::string fontName(const std::string& family, int pixels) {
    g_autoptr(PangoFontDescription) desc = pango_font_description_new();
    pango_font_description_set_family(desc, family.c_str());
    pango_font_description_set_size(desc, static_cast<int>(pointsFromPixels(pixels) * PANGO_SCALE));
    g_autofree char* name = pango_font_description_to_string(desc);
    return name;
  }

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

  std::string matchedFontFamily(FontRole role, int pixels) {
    std::string alias = resolveFontFamily({}, role);
    // Pango 1.56 has no g_autoptr cleanup for PangoContext.
    const std::unique_ptr<PangoContext, decltype(&g_object_unref)> context(newFontContext(), g_object_unref);
    g_autoptr(PangoFontDescription) desc = newFontDescription({.family = alias}, {}, pixels);
    g_autoptr(PangoFont) font = pango_context_load_font(context.get(), desc);
    g_autoptr(PangoFontDescription) actual = font ? pango_font_describe(font) : nullptr;
    const char* name = actual ? pango_font_description_get_family(actual) : nullptr;
    return name ? name : alias;
  }

  const std::vector<std::string>& installedFontFamilies(FontRole role) {
    struct Families {
      std::vector<std::string> all, monospace;
    };
    static Families families;
    static std::optional<std::uint64_t> listedGeneration;
    if (const auto generation = fontConfigGeneration(); listedGeneration != generation) {
      listedGeneration = generation;
      PangoFontFamily** fonts = nullptr;
      int count = 0;
      pango_font_map_list_families(fontMap(), &fonts, &count);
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
      families = std::move(names);
    }
    return role == FontRole::Monospace ? families.monospace : families.all;
  }

} // namespace text
