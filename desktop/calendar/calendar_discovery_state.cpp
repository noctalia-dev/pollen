#include "calendar/calendar_discovery_state.h"

#include "core/log.h"

#include <algorithm>
#include <nlohmann/json.hpp>
#include <unordered_set>

namespace calendar {

  namespace {
    constexpr Logger kLog("calendar-discovery");
  }

  std::string serializeCalendarSources(const std::vector<CalendarSource>& sources) {
    nlohmann::json items = nlohmann::json::array();
    for (const CalendarSource& source : sources) {
      if (source.id.empty()) {
        continue;
      }
      items.push_back({
          {"id", source.id},
          {"name", source.name},
          {"default_selected", source.defaultSelected},
      });
    }
    return nlohmann::json{{"calendars", std::move(items)}}.dump();
  }

  std::vector<CalendarSource> parseCalendarSources(std::string_view value) {
    std::vector<CalendarSource> sources;
    if (value.empty()) {
      return sources;
    }

    try {
      const auto root = nlohmann::json::parse(value);
      const auto calendars = root.find("calendars");
      if (calendars == root.end() || !calendars->is_array()) {
        return sources;
      }

      for (const auto& item : *calendars) {
        CalendarSource source;
        source.id = item.value("id", std::string{});
        source.name = item.value("name", std::string{});
        source.defaultSelected = item.value("default_selected", true);
        if (source.id.empty()) {
          return {};
        }
        sources.push_back(std::move(source));
      }
    } catch (const nlohmann::json::exception&) {
      kLog.warn("ignoring invalid calendar discovery state");
      return {};
    }
    return sources;
  }

  std::vector<std::string>
  selectedCalendarSourceIds(const std::vector<CalendarSource>& sources, const std::vector<std::string>& selectedIds) {
    if (selectedIds.empty()) {
      std::vector<std::string> ids;
      ids.reserve(sources.size());
      for (const CalendarSource& source : sources) {
        if (!source.id.empty() && source.defaultSelected) {
          ids.push_back(source.id);
        }
      }
      return ids;
    }

    const std::unordered_set<std::string> selected(selectedIds.begin(), selectedIds.end());
    std::vector<std::string> ids;
    ids.reserve(sources.size());
    for (const CalendarSource& source : sources) {
      if (selected.contains(source.id)) {
        ids.push_back(source.id);
      }
    }
    return ids;
  }

  std::vector<std::string>
  normalizeCalendarSelection(const std::vector<CalendarSource>& sources, std::vector<std::string> selectedIds) {
    // A selection equal to the defaults is stored as [], so a Google account follows its sidebar ticks again.
    if (selectedIds.empty()) {
      return {};
    }
    std::size_t defaults = 0;
    for (const auto& source : sources) {
      if (source.defaultSelected) {
        if (!std::ranges::contains(selectedIds, source.id)) {
          return selectedIds;
        }
        ++defaults;
      }
    }
    if (defaults == selectedIds.size()) {
      selectedIds.clear();
    }
    return selectedIds;
  }

} // namespace calendar
