#pragma once

#include "pollen-desktop-ipc/community_palettes.h"

#include <filesystem>
#include <string_view>
#include <vector>

namespace pollen::desktop::theme {
  // Where the downloaded palette is kept. Lives in the state directory, so it outlasts cache cleaners and works
  // offline.
  std::filesystem::path communityPalettePath(std::string_view name);
  // Reads the catalog service's reply. Entries without a name are skipped; an unreadable reply has none.
  std::vector<ipc::community::Palette> parseCommunityCatalog(std::string_view body);
} // namespace pollen::desktop::theme
