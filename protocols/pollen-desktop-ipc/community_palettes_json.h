#pragma once
#include "community_palettes.h"

#include <nlohmann/json.hpp>

namespace pollen::desktop::ipc::community {
  // NOLINTBEGIN(modernize-use-constraints)
  NLOHMANN_JSON_SERIALIZE_ENUM(
      State,
      {{State::Failed, "failed"}, {State::Loading, "loading"}, {State::Offline, "offline"}, {State::Ready, "ready"}}
  )
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Preview, surface, accents)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Palette, name, family, dark, light)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Catalog, state, palettes)
  // NOLINTEND(modernize-use-constraints)
} // namespace pollen::desktop::ipc::community
