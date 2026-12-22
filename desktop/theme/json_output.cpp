#include "theme/json_output.h"

#include "theme/tokens.h"
#include "ui/palette.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <nlohmann/json.hpp>

namespace pollen::desktop::theme {

  namespace {

    std::string hexString(uint32_t argb) {
      char buf[8];
      std::snprintf(buf, sizeof(buf), "#%06x", argb & 0x00ffffffU);
      return std::string(buf);
    }

    nlohmann::ordered_json tokenMap(const std::unordered_map<std::string, uint32_t>& tokens) {
      nlohmann::ordered_json out = nlohmann::ordered_json::object();
      for (size_t i = 0; i < kTokenCount; ++i) {
        const std::string key(kTokens[i]);
        auto it = tokens.find(key);
        if (it != tokens.end()) {
          out[key] = hexString(it->second);
        } else {
          out[key] = nullptr;
        }
      }
      return out;
    }

    std::optional<uint32_t> parseHexArgb(std::string_view hex) {
      if (hex.size() != 7 || hex.front() != '#') {
        return std::nullopt;
      }
      uint32_t rgb = 0;
      const auto [ptr, ec] = std::from_chars(hex.data() + 1, hex.data() + hex.size(), rgb, 16);
      if (ec != std::errc{} || ptr != hex.data() + hex.size()) {
        return std::nullopt;
      }
      return 0xff000000U | rgb;
    }

    bool parseTokenMap(const nlohmann::json& obj, std::unordered_map<std::string, uint32_t>& out) {
      if (!obj.is_object()) {
        return false;
      }
      for (const auto& [key, val] : obj.items()) {
        if (val.is_null()) {
          continue;
        }
        if (!val.is_string()) {
          return false;
        }
        const auto parsed = parseHexArgb(val.get_ref<const std::string&>());
        if (!parsed) {
          return false;
        }
        out.insert_or_assign(key, *parsed);
      }
      return std::ranges::all_of(kColorRoleTokens, [&](const auto& role) {
        return out.contains(std::string(role.token));
      });
    }
  } // namespace

  std::optional<GeneratedPalette> parseGeneratedPalette(const nlohmann::json& doc) {
    GeneratedPalette generated;
    if (!doc.contains("dark")
        || !doc.contains("light")
        || !parseTokenMap(doc.at("dark"), generated.dark)
        || !parseTokenMap(doc.at("light"), generated.light)) {
      return std::nullopt;
    }
    return generated;
  }

  std::string toJson(const GeneratedPalette& palette, Scheme /*scheme*/, Variant variant) {
    if (variant == Variant::Dark) {
      return tokenMap(palette.dark).dump(2);
    }
    if (variant == Variant::Light) {
      return tokenMap(palette.light).dump(2);
    }
    nlohmann::ordered_json root = nlohmann::ordered_json::object();
    root["dark"] = tokenMap(palette.dark);
    root["light"] = tokenMap(palette.light);
    return root.dump(2);
  }

} // namespace pollen::desktop::theme
