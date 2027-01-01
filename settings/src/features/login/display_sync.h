#pragma once

#include <gio/gio.h>
#include <nlohmann/json_fwd.hpp>

namespace pollen::login {
  // Worker only. The caller captures the actual output state before starting another preview.
  bool syncLockOutput(GCancellable* cancel);
  bool syncPointer(GCancellable* cancel);
  bool syncDisplays(const nlohmann::json& outputs, GCancellable* cancel);
} // namespace pollen::login
