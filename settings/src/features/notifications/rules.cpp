#include "features/notifications/rules.h"

#include "util/string_utils.h"

#include <algorithm>
#include <regex>

namespace pollen::notifications {
  namespace {
    constexpr std::string_view kSpecial = R"(\.^$|()[]{}*+?)";

    std::string literalPattern(std::string_view words) {
      std::string pattern;
      for (char c : words) {
        if (kSpecial.contains(c)) {
          pattern += '\\';
        }
        pattern += c;
      }
      return pattern;
    }
  } // namespace

  void Action::apply(Filter& filter) const {
    filter.showToast = popup;
    filter.saveHistory = history;
    filter.playSound = sound;
    filter.bypassDnd = bypass;
  }

  bool Action::matches(const Filter& filter) const {
    return popup == filter.showToast
        && history == filter.saveHistory
        && (!popup || (sound == filter.playSound && bypass == filter.bypassDnd));
  }

  Draft::Draft(Filter initial) : filter(std::move(initial)) {
    if (filter.name.empty()) {
      actions.front().apply(filter);
    }
    // Only reopen a pattern as plain text if it round-trips exactly (notificationPatterns).
    const auto& pattern = filter.matchContent;
    for (std::size_t i = 0; i < pattern.size(); ++i) {
      if (pattern[i] == '\\' && i + 1 < pattern.size() && kSpecial.contains(pattern[i + 1])) {
        ++i;
      }
      message += pattern[i];
    }
    if (literalPattern(message) != pattern) {
      regex = true;
      message = pattern;
    }
    if (filter.overrideDuration.value_or(0) > 0) {
      timedDuration = *filter.overrideDuration;
    }
    expanded = regex
        || (filter.showToast && !filter.overrideDuration && !filter.allowPermanent)
        || std::ranges::none_of(actions, [&](const auto& action) { return action.matches(filter); });
  }

  const char* Draft::error() const {
    if (StringUtils::isBlank(filter.match) && StringUtils::isBlank(message)) {
      return "settings.filters.required";
    }
    if (regex) {
      try {
        static_cast<void>(std::regex(message, std::regex::ECMAScript | std::regex::icase));
      } catch (const std::regex_error&) {
        return "settings.filters.invalid";
      }
    }
    return nullptr;
  }

  Filter Draft::result(const Filters& existing) const {
    auto next = filter;
    next.match = StringUtils::trim(filter.match);
    next.matchContent = regex ? message : literalPattern(message);
    if (next.name.empty()) {
      for (std::size_t n = 1;; ++n) {
        next.name = "rule-" + std::to_string(n);
        if (!std::ranges::contains(existing, next.name, &Filter::name)) {
          break;
        }
      }
    }
    return next;
  }
} // namespace pollen::notifications
