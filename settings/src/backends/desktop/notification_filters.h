#pragma once

#include "backends/config_document.h"

namespace pollen::desktop {
  inline constexpr auto kFilterOrder = "notification.filter_order";

  NotificationFilters readFilters(const nlohmann::json& document);
  nlohmann::json filterTable(const NotificationFilters& filters);
  void appendFilterEdits(
      nlohmann::json& pending, const std::optional<ConfigValue>& value, const NotificationFilters& inherited
  );
} // namespace pollen::desktop
