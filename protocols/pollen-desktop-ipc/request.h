#pragma once

#include "calendar.h"

#include <cstddef>
#include <cstring>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace pollen::desktop::ipc {
  inline constexpr std::size_t kMaxRequestBytes = 64 * 1024;
  // Settings numbers all connectors in this order, including disabled displays (displayLayout in model_test).
  inline constexpr std::string_view displayConnectors = "connectors";

  // Both ends own a parsed password, including when validation or transport fails.
  struct PasswordGuard {
    nlohmann::json& request;
    ~PasswordGuard() {
      if (auto it = request.find(calendar::password); it != request.end() && it->is_string()) {
        auto& value = it->get_ref<std::string&>();
        ::explicit_bzero(value.data(), value.size());
        value.clear();
      }
    }
  };
} // namespace pollen::desktop::ipc
