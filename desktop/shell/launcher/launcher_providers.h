#pragma once

#include "icons/icon_resolver.h"
#include "launcher/launcher_provider.h"
#include "launcher/usage_tracker.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ConfigService;

// The registered result providers: routes a query to those it concerns, ranks what they return with the usage
// history and resolves its icons.
class LauncherProviders {
public:
  static constexpr std::string_view kApplicationsId = "Applications";

  struct Callbacks {
    // An async provider has fresh results for the current query.
    std::function<void()> resultsChanged;
    std::function<void(const std::string& query)> queryRequested;
    // A deferred activation finished.
    std::function<void(const LauncherProvider& provider, const std::string& resultId, bool copied)> activationDone;
  };

  struct Query {
    std::string_view text;
    // Asks only this provider and skips prefix routing and the overview.
    std::string_view scopedProviderId;
    // Sends the whole text to this provider, as if its prefix had been typed.
    std::string_view viewProviderId;
    // Without text only applications are listed, and their categories stay available next to a provider's own.
    bool browsing = false;
    int iconSize = 0;
  };

  struct Matches {
    std::vector<LauncherResult> results;
    // Set when a single provider answered.
    std::string providerId;
    // The results are the providers themselves.
    bool overview = false;
    bool loading = false;
    bool hasRecentlyUsed = false;
    std::vector<LauncherCategory> categories;
    // The answering provider's own categories, only while browsing.
    std::vector<LauncherCategory> providerCategories;
  };

  LauncherProviders(const ConfigService& config, Callbacks callbacks);

  void add(std::unique_ptr<LauncherProvider> provider);
  // Drop every dynamically-registered (plugin-backed) provider, so the enabled
  // plugin set can be re-applied without disturbing the built-in providers.
  void removeDynamic();
  // Drop providers whose stable id starts with `prefix` (e.g. custom lists, "list.").
  void removeWithIdPrefix(std::string_view prefix);
  LauncherProvider* find(std::string_view id) const;

  void onOpen();
  void onClose();

  Matches query(const Query& query);
  void recordActivation(const LauncherProvider& provider, std::string_view resultId);
  // The prefix an overview result stands for. Empty for other results.
  static std::optional<std::string> overviewPrefix(const LauncherResult& result);

private:
  void applyConfig(LauncherProvider& provider) const;
  void gather(const Query& query, Matches& matches);
  // Asks one provider and adds usage metadata to what it returns.
  std::vector<LauncherResult>
  ask(const LauncherProvider& provider, std::string_view text, bool prefixed, Matches& matches);
  std::vector<LauncherResult> overview(std::string_view text) const;
  void resolveIcons(std::vector<LauncherResult>& results, int size);

  const ConfigService& m_config;
  Callbacks m_callbacks;
  std::vector<std::unique_ptr<LauncherProvider>> m_providers;
  UsageTracker m_usage;
  IconResolver m_iconResolver{true};
  std::uint64_t m_desktopEntriesVersion = 0;
};
