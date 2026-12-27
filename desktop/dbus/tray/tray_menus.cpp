#include "dbus/tray/tray_menus.h"

#include "core/log.h"
#include "dbus/session_bus.h"
#include "dbus/tray/tray_dbusmenu.h"

#include <algorithm>
#include <optional>

namespace {

  constexpr Logger kLog("tray");
  constexpr auto kMenuInterface = "com.canonical.dbusmenu";

  // Recursively decode a tray::DbusMenuLayout into retained item + child-id maps.
  // Visibility is applied when entries are read for display, not while storing,
  // so later ItemsPropertiesUpdated patches can reveal previously hidden rows.
  void ingestLayoutNode(
      const tray::DbusMenuLayout& node, std::unordered_map<std::int32_t, TrayMenuEntry>& entriesById,
      std::unordered_map<std::int32_t, std::vector<std::int32_t>>& childrenByParent
  ) {
    const auto nodeId = std::get<0>(node);
    const auto& children = std::get<2>(node);

    std::vector<std::int32_t> childIds;
    childIds.reserve(children.size());
    for (const auto& childValue : children) {
      try {
        const auto child = childValue.get<tray::DbusMenuLayout>();
        auto entry = tray::decodeMenuEntry(child);
        const auto entryId = entry.id;
        if (entryId > 0) {
          entriesById[entryId] = std::move(entry);
          childIds.push_back(entryId);
        }
        ingestLayoutNode(child, entriesById, childrenByParent);
      } catch (const sdbus::Error&) {
      }
    }
    childrenByParent[nodeId] = std::move(childIds);
  }

  std::vector<TrayMenuEntry> entriesForParent(
      const std::unordered_map<std::int32_t, TrayMenuEntry>& entriesById,
      const std::unordered_map<std::int32_t, std::vector<std::int32_t>>& childrenByParent, std::int32_t parentId
  ) {
    std::vector<TrayMenuEntry> out;
    const auto childrenIt = childrenByParent.find(parentId);
    if (childrenIt == childrenByParent.end()) {
      return out;
    }

    out.reserve(childrenIt->second.size());
    for (const auto childId : childrenIt->second) {
      const auto entryIt = entriesById.find(childId);
      if (entryIt == entriesById.end() || !tray::displayableMenuEntry(entryIt->second)) {
        continue;
      }
      out.push_back(entryIt->second);
    }
    return out;
  }

} // namespace

TrayMenus::TrayMenus(SessionBus& bus, ChangeCallback onChanged) : m_bus(bus), m_onChanged(std::move(onChanged)) {}

void TrayMenus::drop(const std::string& itemId) { m_caches.erase(itemId); }

bool TrayMenus::hasMenu(const std::string& itemId) const {
  const auto it = m_caches.find(itemId);
  return it != m_caches.end() && it->second.proxy != nullptr;
}

std::vector<TrayMenuEntry> TrayMenus::rootEntries(const std::string& itemId) {
  auto cacheIt = m_caches.find(itemId);
  if (cacheIt == m_caches.end() || cacheIt->second.proxy == nullptr) {
    return {};
  }

  auto entries = entriesForParent(cacheIt->second.entriesById, cacheIt->second.childrenByParent, 0);

  // If we already have root entries, keep showing them even when a provider
  // emits noisy root invalidations.
  if (!cacheIt->second.rootLoaded && entries.empty()) {
    requestMenuSubtree(itemId, 0);
  }

  if (entries.empty() && !cacheIt->second.loadingParents.contains(0)) {
    requestMenuSubtree(itemId, 0, true);
  }
  return entries;
}

std::vector<TrayMenuEntry> TrayMenus::entriesFor(const std::string& itemId, std::int32_t parentId) {
  const auto cacheIt = m_caches.find(itemId);
  if (cacheIt == m_caches.end() || cacheIt->second.proxy == nullptr) {
    return {};
  }
  auto& cache = cacheIt->second;
  auto entries = entriesForParent(cache.entriesById, cache.childrenByParent, parentId);
  if (!entries.empty()) {
    return entries;
  }

  // Parent's children weren't populated by the recursive root fetch (some apps
  // populate submenus lazily on AboutToShow). Request the subtree and let the
  // tray menu refresh when the async reply arrives.
  if (!cache.loadingParents.contains(parentId)) {
    requestMenuSubtree(itemId, parentId, true);
  }
  return entries;
}

void TrayMenus::refreshOnOpen(const std::string& itemId, std::int32_t entryId) {
  if (entryId != 0) {
    requestMenuSubtree(itemId, entryId, true);
    return;
  }

  const auto it = m_caches.find(itemId);
  if (it == m_caches.end() || !it->second.proxy) {
    return;
  }

  // Some providers serve GetLayout but never answer AboutToShow. Fetch a missing
  // root immediately and keep the open notification separate from cache reads.
  requestMenuSubtree(itemId, 0);
  try {
    it->second.proxy->callMethodAsync("AboutToShow")
        .onInterface(kMenuInterface)
        .withTimeout(std::chrono::milliseconds(500))
        .withArguments(entryId)
        .uponReplyInvoke([this, itemId,
                          generation = it->second.generation](std::optional<sdbus::Error> error, bool needsUpdate) {
          if (error.has_value()) {
            kLog.debug("root AboutToShow failed id={} err={}", itemId, error->what());
            return;
          }
          const auto current = m_caches.find(itemId);
          if (current == m_caches.end() || current->second.generation != generation) {
            return;
          }
          auto& cache = current->second;
          // Providers can send LayoutUpdated and return false. Property-only
          // changes are already applied by ItemsPropertiesUpdated.
          if (!needsUpdate && cache.rootLoaded) {
            return;
          }
          if (cache.loadingParents.contains(0)) {
            cache.rootRefreshPending = true;
            return;
          }
          requestMenuSubtree(itemId, 0, true);
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("root AboutToShow async setup failed id={} err={}", itemId, e.what());
  }
}

bool TrayMenus::click(const std::string& itemId, std::int32_t entryId) {
  const auto it = m_caches.find(itemId);
  if (it == m_caches.end() || it->second.proxy == nullptr) {
    return false;
  }
  const auto timestamp = static_cast<std::uint32_t>(
      std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()
  );
  try {
    it->second.proxy->callMethodAsync("Event")
        .onInterface(kMenuInterface)
        .withTimeout(std::chrono::milliseconds(1000))
        .withArguments(entryId, std::string("clicked"), sdbus::Variant{std::int32_t{0}}, timestamp)
        .uponReplyInvoke([itemId, entryId](std::optional<sdbus::Error> error) {
          if (error.has_value()) {
            kLog.debug("dbusmenu clicked failed id={} entryId={} err={}", itemId, entryId, error->what());
          }
        });
    // Async call: true means dispatch succeeded locally, not remote activation completion.
    return true;
  } catch (const sdbus::Error& e) {
    kLog.debug("dbusmenu clicked dispatch failed id={} entryId={} err={}", itemId, entryId, e.what());
    return false;
  }
}

void TrayMenus::fetchMenuProperties(
    const std::string& itemId, const std::vector<std::int32_t>& entryIds, std::function<void(bool)> callback
) {
  if (entryIds.empty()) {
    callback(false);
    return;
  }

  auto cacheIt = m_caches.find(itemId);
  if (cacheIt == m_caches.end() || cacheIt->second.proxy == nullptr) {
    callback(false);
    return;
  }
  auto& cache = cacheIt->second;

  try {
    cache.proxy->callMethodAsync("GetGroupProperties")
        .onInterface(kMenuInterface)
        .withTimeout(std::chrono::milliseconds(1000))
        .withArguments(entryIds, tray::requestedMenuProperties())
        .uponReplyInvoke([this, itemId, entryIds, callback = std::move(callback)](
                             std::optional<sdbus::Error> error,
                             const std::vector<tray::DbusMenuItemProperties>& properties
                         ) {
          auto replyCacheIt = m_caches.find(itemId);
          if (replyCacheIt == m_caches.end() || replyCacheIt->second.proxy == nullptr) {
            callback(false);
            return;
          }
          auto& replyCache = replyCacheIt->second;

          if (error.has_value()) {
            kLog.debug("GetGroupProperties failed id={} entries={} err={}", itemId, entryIds.size(), error->what());
            callback(false);
            return;
          }

          std::unordered_map<std::int32_t, std::map<std::string, sdbus::Variant>> propertiesById;
          propertiesById.reserve(properties.size());
          for (const auto& itemProperties : properties) {
            propertiesById.emplace(std::get<0>(itemProperties), std::get<1>(itemProperties));
          }

          bool hasDisplayable = false;
          for (const auto entryId : entryIds) {
            TrayMenuEntry entry;
            entry.id = entryId;
            if (const auto propsIt = propertiesById.find(entryId); propsIt != propertiesById.end()) {
              tray::applyMenuEntryProperties(entry, propsIt->second, true);
            }
            // Note: This write is intentionally generation-agnostic. If the cache's generation has changed,
            // a new layout fetch will soon clear or overwrite entriesById. The caller checks generation before acting.
            replyCache.entriesById[entryId] = entry;
            hasDisplayable = hasDisplayable || tray::displayableMenuEntry(entry);
          }

          callback(hasDisplayable);
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("GetGroupProperties failed id={} entries={} err={}", itemId, entryIds.size(), e.what());
    callback(false);
  }
}

void TrayMenus::requestMenuSubtree(const std::string& itemId, std::int32_t parentId, bool force) {
  auto cacheIt = m_caches.find(itemId);
  if (cacheIt == m_caches.end() || cacheIt->second.proxy == nullptr) {
    return;
  }
  auto& cache = cacheIt->second;

  if (!force && cache.loadedParents.contains(parentId)) {
    return;
  }
  if (cache.loadingParents.contains(parentId)) {
    return;
  }

  const auto now = std::chrono::steady_clock::now();
  if (const auto retryIt = cache.nextRetryAt.find(parentId);
      retryIt != cache.nextRetryAt.end() && now < retryIt->second) {
    return;
  }

  cache.loadingParents.insert(parentId);
  const auto generation = cache.generation;

  if (parentId == 0) {
    requestMenuLayoutAfterAboutToShow(itemId, parentId, generation);
    return;
  }

  try {
    cache.proxy->callMethodAsync("AboutToShow")
        .onInterface(kMenuInterface)
        .withTimeout(std::chrono::milliseconds(500))
        .withArguments(parentId)
        .uponReplyInvoke([this, itemId, parentId, generation](std::optional<sdbus::Error> error, bool /*needsUpdate*/) {
          if (error.has_value()) {
            kLog.debug("AboutToShow failed id={} parent={} err={}", itemId, parentId, error->what());
          }
          requestMenuLayoutAfterAboutToShow(itemId, parentId, generation);
        });
  } catch (const sdbus::Error& e) {
    cache.loadingParents.erase(parentId);
    kLog.debug("AboutToShow async setup failed id={} parentId={} err={}", itemId, parentId, e.what());
  }
}

void TrayMenus::requestMenuLayoutAfterAboutToShow(
    const std::string& itemId, std::int32_t parentId, std::uint64_t generation
) {
  auto cacheIt = m_caches.find(itemId);
  if (cacheIt == m_caches.end() || cacheIt->second.proxy == nullptr) {
    return;
  }
  auto& cache = cacheIt->second;
  if (cache.generation != generation) {
    return;
  }

  try {
    cache.proxy->callMethodAsync("GetLayout")
        .onInterface(kMenuInterface)
        .withTimeout(std::chrono::milliseconds(2000))
        .withArguments(parentId, static_cast<std::int32_t>(-1), tray::requestedMenuProperties())
        .uponReplyInvoke([this, itemId, parentId, generation](
                             std::optional<sdbus::Error> error, std::uint32_t revision, tray::DbusMenuLayout layout
                         ) {
          auto replyCacheIt = m_caches.find(itemId);
          if (replyCacheIt == m_caches.end() || replyCacheIt->second.proxy == nullptr) {
            return;
          }
          auto& replyCache = replyCacheIt->second;
          if (replyCache.generation != generation) {
            return;
          }

          const auto before = entriesForParent(replyCache.entriesById, replyCache.childrenByParent, parentId);
          replyCache.loadingParents.erase(parentId);
          if (parentId == 0 && replyCache.rootRefreshPending) {
            // Coalesce updates that raced the previous layout request.
            replyCache.rootRefreshPending = false;
            if (!error.has_value()) {
              requestMenuSubtree(itemId, 0, true);
            }
          }

          if (error.has_value()) {
            std::uint8_t& streak = replyCache.failureStreak[parentId];
            streak = static_cast<std::uint8_t>(std::min<int>(4, static_cast<int>(streak) + 1));
            const int exponent = std::min<int>(4, static_cast<int>(streak));
            const auto backoff = std::chrono::milliseconds(250 * (1 << exponent));
            replyCache.nextRetryAt[parentId] = std::chrono::steady_clock::now() + backoff;
            kLog.debug(
                "GetLayout failed id={} parent={} err={} streak={} backoffMs={}", itemId, parentId, error->what(),
                streak, backoff.count()
            );
            return;
          }

          replyCache.failureStreak.erase(parentId);
          replyCache.nextRetryAt.erase(parentId);

          replyCache.revision = revision;
          ingestLayoutNode(layout, replyCache.entriesById, replyCache.childrenByParent);

          const auto layoutRootId = std::get<0>(layout);
          if (layoutRootId != parentId) {
            if (const auto rootChildrenIt = replyCache.childrenByParent.find(layoutRootId);
                rootChildrenIt != replyCache.childrenByParent.end()) {
              replyCache.childrenByParent[parentId] = rootChildrenIt->second;
            }
          }

          auto after = entriesForParent(replyCache.entriesById, replyCache.childrenByParent, parentId);
          const bool needsPropertyFallback = after.empty();
          std::vector<std::int32_t> layoutChildIds;
          if (needsPropertyFallback) {
            layoutChildIds = tray::childIdsFromLayoutProperties(layout);
          }

          replyCache.loadedParents.insert(parentId);
          if (parentId == 0) {
            replyCache.rootLoaded = true;
          }

          if (needsPropertyFallback && !layoutChildIds.empty()) {
            replyCache.childrenByParent[parentId] = layoutChildIds;
            fetchMenuProperties(itemId, layoutChildIds, [this, itemId, parentId, generation, before](bool fetched) {
              auto postFetchCacheIt = m_caches.find(itemId);
              if (postFetchCacheIt == m_caches.end() || postFetchCacheIt->second.proxy == nullptr) {
                return;
              }
              auto& postFetchCache = postFetchCacheIt->second;
              if (postFetchCache.generation != generation) {
                return;
              }

              const auto afterFallback =
                  entriesForParent(postFetchCache.entriesById, postFetchCache.childrenByParent, parentId);
              if (fetched) {
                kLog.debug(
                    "dbusmenu children-property fallback id={} parentId={} children={} entries={}", itemId, parentId,
                    postFetchCache.childrenByParent[parentId].size(), afterFallback.size()
                );
              }
              if (before != afterFallback) {
                m_onChanged();
              }
            });
            return;
          }

          if (before != after) {
            m_onChanged();
          }
        });
  } catch (const sdbus::Error& e) {
    cache.loadingParents.erase(parentId);
    kLog.debug("GetLayout async setup failed id={} parentId={} err={}", itemId, parentId, e.what());
  }
}

void TrayMenus::ensure(const std::string& itemId, const std::string& busName, const std::string& menuPath) {
  if (busName.empty() || menuPath.empty()) {
    return;
  }
  const auto existing = m_caches.find(itemId);
  if (existing != m_caches.end() && existing->second.proxy != nullptr) {
    return;
  }

  try {
    auto proxy = sdbus::createProxy(m_bus.connection(), sdbus::ServiceName{busName}, sdbus::ObjectPath{menuPath});

    // LayoutUpdated(rev, parent): server is telling us the subtree rooted at
    // `parent` changed. Invalidate incrementally to avoid feedback loops where
    // providers emit many LayoutUpdated signals while we're already loading.
    proxy->uponSignal("LayoutUpdated")
        .onInterface(kMenuInterface)
        .call([this, itemId](std::uint32_t revision, std::int32_t parent) {
          if (auto it = m_caches.find(itemId); it != m_caches.end()) {
            auto& cache = it->second;

            if (parent <= 0 && cache.rootLoaded && cache.revision == revision) {
              return;
            }

            if (const auto revIt = cache.lastLayoutUpdatedRevisionByParent.find(parent);
                revIt != cache.lastLayoutUpdatedRevisionByParent.end() && revIt->second == revision) {
              return;
            }
            cache.lastLayoutUpdatedRevisionByParent[parent] = revision;
            cache.revision = revision;

            // While root is loading or not yet established, suppress all
            // layout-updated churn. The in-flight root fetch will converge us.
            if (cache.loadingParents.contains(0) || !cache.rootLoaded) {
              return;
            }

            if (parent <= 0) {
              const bool hadVisibleRootEntries =
                  !entriesForParent(cache.entriesById, cache.childrenByParent, 0).empty();

              // Soft-invalidate root: keep current snapshot visible and let the
              // next normal menu pull refresh it. Avoid force-refresh here,
              // which can cause redraw loops on noisy providers.
              cache.loadedParents.erase(0);
              cache.loadingParents.erase(0);
              cache.nextRetryAt.erase(0);
              cache.failureStreak.erase(0);
              cache.rootLoaded = false;

              if (hadVisibleRootEntries) {
                return;
              }
            } else {
              // Invalidate only the changed subtree parent so we don't discard
              // an otherwise usable root snapshot.
              cache.loadedParents.erase(parent);
              cache.loadingParents.erase(parent);
              cache.nextRetryAt.erase(parent);
              cache.failureStreak.erase(parent);
            }
          }
          m_onChanged();
        });

    // ItemsPropertiesUpdated(updated, removed): fine-grained property changes.
    // Patch retained rows in place. This keeps checked/radio/visible state in
    // sync without forcing another GetLayout round-trip for every state change.
    // Signature matches the dbusmenu spec (a(ia{sv}) + a(ias)).
    using PropertiesUpdate = std::vector<sdbus::Struct<std::int32_t, std::map<std::string, sdbus::Variant>>>;
    using PropertiesRemoved = std::vector<sdbus::Struct<std::int32_t, std::vector<std::string>>>;
    proxy->uponSignal("ItemsPropertiesUpdated")
        .onInterface(kMenuInterface)
        .call([this, itemId](const PropertiesUpdate& updated, const PropertiesRemoved& removed) {
          auto it = m_caches.find(itemId);
          if (it == m_caches.end()) {
            return;
          }

          bool changed = false;
          for (const auto& itemProperties : updated) {
            const auto entryId = std::get<0>(itemProperties);
            if (entryId <= 0) {
              continue;
            }
            auto& entry = it->second.entriesById[entryId];
            if (entry.id == 0) {
              entry.id = entryId;
            }
            const auto before = entry;
            tray::applyMenuEntryProperties(entry, std::get<1>(itemProperties), false);
            changed = changed || before != entry;
          }

          for (const auto& removedProperties : removed) {
            const auto entryId = std::get<0>(removedProperties);
            auto entryIt = it->second.entriesById.find(entryId);
            if (entryIt == it->second.entriesById.end()) {
              continue;
            }
            const auto before = entryIt->second;
            tray::applyMenuEntryProperties(entryIt->second, {}, false, std::get<1>(removedProperties));
            changed = changed || before != entryIt->second;
          }

          if (changed) {
            if (it->second.loadingParents.contains(0) && !it->second.rootLoaded) {
              // During initial root hydration, providers can emit many partial
              // property updates; emitting here causes redraw storms.
              return;
            }
            m_onChanged();
          }
        });

    MenuCache cache;
    cache.proxy = std::move(proxy);
    cache.generation = 1;
    m_caches[itemId] = std::move(cache);
  } catch (const sdbus::Error& e) {
    kLog.debug("menuCache: failed to create proxy for id={} err={}", itemId, e.what());
  }
}

void TrayMenus::sendEvent(const std::string& itemId, std::int32_t entryId, const std::string& eventName) {
  auto it = m_caches.find(itemId);
  if (it == m_caches.end() || it->second.proxy == nullptr) {
    return;
  }
  const auto timestamp = static_cast<std::uint32_t>(
      std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()
  );
  try {
    it->second.proxy->callMethodAsync("Event")
        .onInterface(kMenuInterface)
        .withTimeout(std::chrono::milliseconds(500))
        .withArguments(entryId, eventName, sdbus::Variant{std::int32_t{0}}, timestamp)
        .uponReplyInvoke([itemId, entryId, eventName](std::optional<sdbus::Error> error) {
          if (error.has_value()) {
            kLog.debug(
                "dbusmenu Event failed id={} entryId={} event={} err={}", itemId, entryId, eventName, error->what()
            );
          }
        });
  } catch (const sdbus::Error& e) {
    kLog.debug("dbusmenu Event dispatch failed id={} entryId={} event={} err={}", itemId, entryId, eventName, e.what());
  }
}
