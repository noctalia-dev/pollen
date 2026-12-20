#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <sdbus-c++/sdbus-c++.h>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class SessionBus;

struct TrayMenuEntry {
  std::int32_t id = 0;
  std::string label;
  std::string iconName;
  std::vector<std::uint8_t> iconData;
  bool enabled = true;
  bool visible = true;
  bool separator = false;
  bool hasSubmenu = false;
  bool checkmark = false;
  bool radio = false;
  std::int32_t toggleState = -1;

  bool operator==(const TrayMenuEntry&) const = default;
};

// Per-item com.canonical.dbusmenu caches: one proxy per item menu, the decoded entry tree, lazy
// subtree loading through AboutToShow, retry backoff, and opened/closed/clicked events.
class TrayMenus {
public:
  using ChangeCallback = std::function<void()>;

  TrayMenus(SessionBus& bus, ChangeCallback onChanged);

  // Creates (or keeps) the cache for `itemId` at `menuPath` on `busName`.
  void ensure(const std::string& itemId, const std::string& busName, const std::string& menuPath);
  void drop(const std::string& itemId);
  [[nodiscard]] bool hasMenu(const std::string& itemId) const;

  // Displayable root entries; requests the root subtree when it is missing.
  [[nodiscard]] std::vector<TrayMenuEntry> rootEntries(const std::string& itemId);
  // Displayable children of `parentId`; requests the subtree when it is missing.
  [[nodiscard]] std::vector<TrayMenuEntry> entriesFor(const std::string& itemId, std::int32_t parentId);
  // Some providers populate rows only after "opened"; refresh unless the root is already hydrated.
  void refreshOnOpen(const std::string& itemId, std::int32_t entryId);

  void sendEvent(const std::string& itemId, std::int32_t entryId, const std::string& eventName);
  // Dispatches Event("clicked"); true means the call was sent, not that the action completed.
  [[nodiscard]] bool click(const std::string& itemId, std::int32_t entryId);

private:
  struct MenuCache {
    std::unique_ptr<sdbus::IProxy> proxy;
    std::unordered_map<std::int32_t, TrayMenuEntry> entriesById;
    // Decoded child ids per parent-id. parentId=0 is the root menu.
    std::unordered_map<std::int32_t, std::vector<std::int32_t>> childrenByParent;
    std::unordered_map<std::int32_t, std::chrono::steady_clock::time_point> nextRetryAt;
    std::unordered_map<std::int32_t, std::uint8_t> failureStreak;
    std::unordered_map<std::int32_t, std::uint32_t> lastLayoutUpdatedRevisionByParent;
    std::unordered_set<std::int32_t> loadedParents;
    std::unordered_set<std::int32_t> loadingParents;
    std::uint32_t revision = 0;
    std::uint64_t generation = 0;
    bool rootLoaded = false;
    bool rootAboutToShowPrimed = false;
  };

  void fetchMenuProperties(
      const std::string& itemId, const std::vector<std::int32_t>& entryIds, std::function<void(bool)> callback
  );
  void requestMenuSubtree(const std::string& itemId, std::int32_t parentId, bool force = false);
  void requestMenuLayoutAfterAboutToShow(const std::string& itemId, std::int32_t parentId, std::uint64_t generation);

  SessionBus& m_bus;
  ChangeCallback m_onChanged;
  std::unordered_map<std::string, MenuCache> m_caches;
};
