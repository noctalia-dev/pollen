#include "shell/launcher/launcher_providers.h"

#include "config/config_service.h"
#include "icons/desktop_entry.h"
#include "launcher/fuzzy_match.h"
#include "util/string_utils.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

namespace {

  // Minimum trimmed query length before prefixed opt-in providers join the global search.
  constexpr std::size_t kGlobalOptInMinChars = 2;
  constexpr double kUsageScorePerCount = 0.1;
  constexpr double kTypedUsageScoreCap = 0.5;
  constexpr std::string_view kOverviewProviderId = "__launcher_provider_overview__";
  constexpr std::string_view kOverviewResultPrefix = "provider:";

  double usageBoostForScore(double score, int usageCount, bool typedQuery) {
    if (usageCount <= 0) {
      return 0.0;
    }

    const double rawBoost = static_cast<double>(usageCount) * kUsageScorePerCount;
    if (!typedQuery) {
      return rawBoost;
    }
    if (!FuzzyMatch::isMatch(score)) {
      return 0.0;
    }

    // For typed searches, usage should nudge close matches without letting a
    // weak fuzzy hit outrank a much stronger lexical match.
    return std::min(rawBoost, kTypedUsageScoreCap);
  }

  void sortByScore(std::vector<LauncherResult>& results) {
    std::ranges::stable_sort(results, std::ranges::greater{}, &LauncherResult::score);
  }

} // namespace

LauncherProviders::LauncherProviders(const ConfigService& config, Callbacks callbacks)
    : m_config(config), m_callbacks(std::move(callbacks)) {}

void LauncherProviders::add(std::unique_ptr<LauncherProvider> provider) {
  applyConfig(*provider);
  provider->initialize();
  provider->setResultsChangedCallback(m_callbacks.resultsChanged);
  provider->setQueryRequestedCallback(m_callbacks.queryRequested);
  provider->setActivationDoneCallback([this, source = provider.get()](const std::string& resultId, bool copied) {
    m_callbacks.activationDone(*source, resultId, copied);
  });
  m_providers.push_back(std::move(provider));
}

void LauncherProviders::removeDynamic() {
  std::erase_if(m_providers, [](const std::unique_ptr<LauncherProvider>& provider) { return provider->isDynamic(); });
}

void LauncherProviders::removeWithIdPrefix(std::string_view prefix) {
  std::erase_if(m_providers, [&](const std::unique_ptr<LauncherProvider>& provider) {
    return provider->id().starts_with(prefix);
  });
}

LauncherProvider* LauncherProviders::find(std::string_view id) const {
  const auto it = std::ranges::find(m_providers, id, [](const auto& provider) { return provider->id(); });
  return it == m_providers.end() ? nullptr : it->get();
}

void LauncherProviders::onOpen() {
  for (auto& provider : m_providers) {
    applyConfig(*provider);
    provider->onLauncherOpened();
  }
}

void LauncherProviders::onClose() {
  for (auto& provider : m_providers) {
    provider->reset();
  }
}

LauncherProviders::Matches LauncherProviders::query(const Query& query) {
  Matches matches;
  gather(query, matches);

  if (query.browsing) {
    if (!matches.providerId.empty()) {
      matches.providerCategories = std::exchange(matches.categories, {});
    }
    if (const LauncherProvider* applications = find(kApplicationsId)) {
      matches.categories = applications->categories();
      matches.hasRecentlyUsed =
          m_config.config().shell.launcher.trackUsage && m_usage.getRecentlyUsedCount(applications->id()) > 0;
    }
  }

  resolveIcons(matches.results, query.iconSize);
  return matches;
}

void LauncherProviders::recordActivation(const LauncherProvider& provider, std::string_view resultId) {
  if (m_config.config().shell.launcher.trackUsage && provider.trackUsage()) {
    m_usage.record(provider.id(), resultId);
  }
}

std::optional<std::string> LauncherProviders::overviewPrefix(const LauncherResult& result) {
  if (result.providerId != kOverviewProviderId || !result.id.starts_with(kOverviewResultPrefix)) {
    return std::nullopt;
  }
  return result.id.substr(kOverviewResultPrefix.size());
}

void LauncherProviders::applyConfig(LauncherProvider& provider) const {
  if (!provider.allowCustomPrefix()) {
    return;
  }
  const auto& launcher = m_config.config().shell.launcher;
  std::string triggerWord(provider.defaultPrefix());
  std::optional<bool> global;
  const std::string key = StringUtils::toLower(provider.id());
  const auto it = std::ranges::find(launcher.providers, key, &LauncherProviderConfig::name);
  if (it != launcher.providers.end()) {
    if (!it->prefix.empty()) {
      triggerWord = it->prefix;
    }
    global = it->global;
  }
  provider.setCustomPrefix(triggerWord.empty() ? std::string() : launcher.providerPrefix + triggerWord);
  provider.setCustomIncludeInGlobalSearch(global);
}

void LauncherProviders::gather(const Query& query, Matches& matches) {
  if (!query.scopedProviderId.empty()) {
    matches.providerId = query.scopedProviderId;
    if (const LauncherProvider* provider = find(query.scopedProviderId)) {
      matches.results = provider->query(query.text);
      matches.loading = provider->isLoading();
      for (auto& result : matches.results) {
        result.providerId = provider->id();
      }
      sortByScore(matches.results);
    }
    return;
  }

  std::string_view text = query.text;
  const LauncherProvider* active = query.viewProviderId.empty() ? nullptr : find(query.viewProviderId);
  if (active == nullptr) {
    // Check for prefix match (longest first)
    for (const auto& provider : m_providers) {
      const std::string_view prefix = provider->prefix();
      if (!prefix.empty()
          && query.text.starts_with(prefix)
          && (active == nullptr || prefix.size() > active->prefix().size())) {
        active = provider.get();
        text = query.text.substr(prefix.size());
      }
    }
  }

  if (active != nullptr) {
    // Trim leading space after prefix
    if (text.starts_with(' ')) {
      text.remove_prefix(1);
    }
    matches.providerId = active->id();
    matches.results = ask(*active, text, true, matches);
    sortByScore(matches.results);
    matches.categories = active->categories();
    return;
  }

  if (text.starts_with(m_config.config().shell.launcher.providerPrefix)) {
    matches.results = overview(text);
    matches.overview = true;
    return;
  }

  // Query default providers (empty prefix), plus prefixed providers that opt into global search.
  // Prefixed opt-in providers (e.g. Session) only contribute once the query is long enough,
  // so opening the launcher with no/short input does not flood it with their entries.
  const bool allowGlobalOptIn = StringUtils::trimView(text).size() >= kGlobalOptInMinChars;
  const bool onlyApplications = query.browsing && text.empty();
  for (const auto& provider : m_providers) {
    if (onlyApplications && provider->id() != kApplicationsId) {
      continue;
    }
    if (!provider->prefix().empty() && (!provider->includeInGlobalSearch() || !allowGlobalOptIn)) {
      continue;
    }
    std::ranges::move(ask(*provider, text, false, matches), std::back_inserter(matches.results));
    std::ranges::move(provider->categories(), std::back_inserter(matches.categories));
  }
  sortByScore(matches.results);
}

std::vector<LauncherResult>
LauncherProviders::ask(const LauncherProvider& provider, std::string_view text, bool prefixed, Matches& matches) {
  auto results = prefixed ? provider.queryPrefixed(text) : provider.query(text);
  matches.loading |= provider.isLoading();
  const auto& launcher = m_config.config().shell.launcher;
  if (launcher.trackUsage && provider.trackUsage()) {
    for (auto& result : results) {
      if (launcher.sortByUsage) {
        const int usageCount = m_usage.getCount(provider.id(), result.id);
        result.score += usageBoostForScore(result.score, usageCount, !text.empty());
      }
      result.recentlyUsedIndex = m_usage.getRecentlyUsedIndex(provider.id(), result.id);
    }
    matches.hasRecentlyUsed |= m_usage.getRecentlyUsedCount(provider.id()) > 0;
  }
  for (auto& result : results) {
    result.providerId = provider.id();
  }
  return results;
}

std::vector<LauncherResult> LauncherProviders::overview(std::string_view text) const {
  const std::string filter =
      StringUtils::toLower(StringUtils::trim(text.substr(m_config.config().shell.launcher.providerPrefix.size())));

  std::vector<LauncherResult> results;
  results.reserve(m_providers.size());
  for (const auto& provider : m_providers) {
    const std::string_view prefix = provider->prefix();
    if (prefix.empty()) {
      continue;
    }

    const std::string title(provider->displayName());
    const std::string prefixText(prefix);
    const std::string searchable = StringUtils::toLower(std::format("{} {}", title, prefixText));
    const double score = filter.empty() ? 0.0 : FuzzyMatch::score(filter, searchable);
    if (!filter.empty() && !FuzzyMatch::isMatch(score)) {
      continue;
    }

    LauncherResult result;
    result.id = std::string(kOverviewResultPrefix) + prefixText;
    result.providerId = std::string(kOverviewProviderId);
    result.title = title;
    result.subtitle = prefixText;
    result.glyphName = std::string(provider->defaultGlyphName());
    result.score = score;
    results.push_back(std::move(result));
  }

  if (!filter.empty()) {
    sortByScore(results);
  }
  return results;
}

void LauncherProviders::resolveIcons(std::vector<LauncherResult>& results, int size) {
  const auto desktopVersion = desktopEntriesVersion();
  if (desktopVersion != m_desktopEntriesVersion) {
    m_iconResolver.invalidateMissingCache();
    m_desktopEntriesVersion = desktopVersion;
  }

  for (auto& result : results) {
    if (result.appId) {
      AppIconRequest request{
          .appId = *result.appId,
          .source = m_config.config().shell.appIconSource,
      };
      if (result.desktopEntryPath.empty()) {
        request.windowIcon = result.iconName;
        request.windowPixels = result.iconPixels;
      } else {
        request.desktopIcon = result.iconName;
      }
      auto resolved = m_iconResolver.resolveAppIcon(request, size);
      result.iconPath = std::move(resolved.icon.path);
      result.iconPixels = std::move(resolved.pixels);
      result.iconName.clear();
    } else if (result.iconPath.empty() && !result.iconName.empty()) {
      result.iconPath = m_iconResolver.resolveAppIcon({.desktopIcon = result.iconName}, size).icon.path;
      result.iconName.clear();
    }
  }
}
