#include "backends/desktop/notification_filters.h"

#include <algorithm>

namespace pollen::desktop {
  namespace keys = ipc::notifications;
  using nlohmann::json;

  NotificationFilters readFilters(const json& document) {
    const auto& table = atPath(document, kNotificationFilters);
    NotificationFilters result;
    for (const auto& [name, row] : table.items()) {
      keys::Filter filter{.name = name};
      filter.enabled = row.value(keys::kEnabled, filter.enabled);
      filter.match = row.value(keys::kMatch, filter.match);
      filter.matchContent = row.value(keys::kMatchContent, filter.matchContent);
      filter.showToast = row.value(keys::kShowToast, filter.showToast);
      filter.saveHistory = row.value(keys::kSaveHistory, filter.saveHistory);
      filter.playSound = row.value(keys::kPlaySound, filter.playSound);
      filter.bypassDnd = row.value(keys::kBypassDnd, filter.bypassDnd);
      filter.allowPermanent = row.value(keys::kAllowPermanent, filter.allowPermanent);
      if (row.contains(keys::kOverrideDuration)) {
        filter.overrideDuration = row.at(keys::kOverrideDuration).get<std::int32_t>();
      }
      filter.allowedUrgencies = row.value(keys::kAllowedUrgencies, filter.allowedUrgencies);
      result.push_back(std::move(filter));
    }
    const auto& order = atPath(document, kFilterOrder);
    if (!order.is_null()) {
      const auto names = order.get<StringList>();
      std::ranges::stable_sort(result, {}, [&](const auto& f) { return std::ranges::find(names, f.name); });
    }
    return result;
  }

  json filterTable(const NotificationFilters& filters) {
    auto table = json::object();
    for (const auto& f : filters) {
      auto& row = table[f.name];
      row = {
          {keys::kEnabled, f.enabled},
          {keys::kMatch, f.match},
          {keys::kMatchContent, f.matchContent},
          {keys::kShowToast, f.showToast},
          {keys::kSaveHistory, f.saveHistory},
          {keys::kPlaySound, f.playSound},
          {keys::kBypassDnd, f.bypassDnd},
          {keys::kAllowPermanent, f.allowPermanent},
          {keys::kAllowedUrgencies, f.allowedUrgencies}
      };
      if (f.overrideDuration) {
        row[keys::kOverrideDuration] = *f.overrideDuration;
      }
    }
    return table;
  }

  void appendFilterEdits(json& pending, const std::optional<ConfigValue>& value, const NotificationFilters& inherited) {
    auto& table = pending[kNotificationFilters];
    auto& order = pending[kFilterOrder];
    if (!value) {
      return;
    }
    const auto& filters = std::get<NotificationFilters>(*value);
    // Only override edited fields of a file-defined rule (notificationOverrides).
    table = filterTable(filters);
    const auto originals = filterTable(inherited);
    for (const auto& [name, row] : originals.items()) {
      if (!table.contains(name)) {
        continue;
      }
      auto& edits = table.at(name);
      for (const auto& [key, original] : row.items()) {
        if (lookup(edits, key) == original) {
          edits.erase(key);
        }
      }
      if (edits.empty()) {
        table.erase(name);
      }
    }
    if (table.empty()) {
      table = nullptr;
    }
    if (!std::ranges::equal(filters, inherited, {}, &keys::Filter::name, &keys::Filter::name)) {
      for (const auto& filter : filters) {
        order.push_back(filter.name);
      }
    }
  }
} // namespace pollen::desktop
