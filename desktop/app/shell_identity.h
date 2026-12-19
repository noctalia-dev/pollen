#pragma once

#include "core/application_identity.h"

// The desktop's library identity: ~/.config/pollen, pollen-desktop.log, POLLEN_DESKTOP_* environment variables.
inline ApplicationIdentity shellApplicationIdentity() {
  return {.name = "pollen-desktop", .envPrefix = "POLLEN_DESKTOP", .configName = "pollen"};
}
