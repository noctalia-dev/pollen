#pragma once

#include <deque>
#include <string>
#include <string_view>
#include <unordered_map>

// Tracks how many times each launcher result has been activated.
// Providers that opt in via LauncherProvider::trackUsage() get their results
// score-boosted based on activation history, surfacing frequently used entries.
class UsageTracker {
public:
  UsageTracker();

  // Always updates the recent list; `countUse` also raises the usage count.
  void record(std::string_view providerId, std::string_view resultId, bool countUse);
  int getCount(std::string_view providerId, std::string_view resultId);
  int getRecentlyUsedIndex(std::string_view providerId, std::string_view resultId);
  std::size_t getRecentlyUsedCount(std::string_view providerId);

private:
  void ensureLoaded();
  void save() const;

  std::string m_usageCountsPath;
  std::string m_recentlyUsedPath;
  bool m_loaded = false;
  std::unordered_map<std::string, std::unordered_map<std::string, int>> m_counts;
  std::unordered_map<std::string, std::deque<std::string>> m_recentlyUsed;
  std::unordered_map<std::string, std::unordered_map<std::string, int>> m_recentlyUsedIndex;
};
