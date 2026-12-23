#include "theme/community_palettes.h"

#include "util/file_utils.h"
#include "util/string_utils.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>

namespace pollen::desktop::theme {
  namespace {
    std::string stringField(const nlohmann::json& object, std::string_view key) {
      const auto it = object.find(key);
      return it != object.end() && it->is_string() ? it->get<std::string>() : std::string{};
    }

    ipc::community::Preview previewField(const nlohmann::json& entry, std::string_view mode) {
      ipc::community::Preview preview;
      if (const auto it = entry.find(mode); it != entry.end() && it->is_object()) {
        preview.surface = stringField(*it, "surface");
        for (const auto* key : {"primary", "secondary", "tertiary", "error"}) {
          if (auto color = stringField(*it, key); !color.empty()) {
            preview.accents.push_back(std::move(color));
          }
        }
      }
      return preview;
    }
  } // namespace

  std::filesystem::path communityPalettePath(std::string_view name) {
    return std::filesystem::path(FileUtils::stateDir())
        / "community-palettes"
        / (StringUtils::urlEncode(name) + ".json");
  }

  std::vector<ipc::community::Palette> parseCommunityCatalog(std::string_view body) {
    std::vector<ipc::community::Palette> palettes;
    const auto root = nlohmann::json::parse(body, nullptr, false);
    if (!root.is_array()) {
      return palettes;
    }
    palettes.reserve(root.size());
    for (const auto& entry : root) {
      if (!entry.is_object()) {
        continue;
      }
      if (auto name = stringField(entry, "name"); !name.empty()) {
        palettes.push_back({
            .name = std::move(name),
            .family = stringField(entry, "base"),
            .dark = previewField(entry, "dark"),
            .light = previewField(entry, "light"),
        });
      }
    }
    std::ranges::sort(palettes, {}, &ipc::community::Palette::name);
    return palettes;
  }
} // namespace pollen::desktop::theme
