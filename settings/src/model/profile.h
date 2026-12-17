#pragma once

#include <string>

namespace pollen {
  struct Profile {
    std::string displayName;
    std::string picture;
  };

  Profile readProfile();
} // namespace pollen
