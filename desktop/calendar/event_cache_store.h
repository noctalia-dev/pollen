#pragma once

#include "calendar/calendar_types.h"
#include "security/encrypted_file_store.h"
#include "security/storage_key_provider.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace calendar {

  enum class CachePersistenceState : std::uint8_t {
    Opening,
    Ready,
    Unavailable,
    Cancelled,
    DeniedOrLocked,
    MissingKey,
    RecoveryRequired,
    BackendError,
  };

  // The encrypted on-disk copy of the synced events: derives its key from the storage key provider,
  // migrates the legacy plaintext cache, and reports its persistence state.
  class EventCacheStore {
  public:
    using Events = std::map<std::string, std::vector<CalendarEvent>>;
    using LoadedCallback = std::function<void(Events)>;

    EventCacheStore(security::StorageKeyProvider& storageKeyProvider, std::function<void()> stateChanged);

    // Re-derives the key for the provider's current state and, once ready, reads the cache; `onLoaded`
    // receives the events whenever a readable cache parses.
    void sync(const LoadedCallback& onLoaded);
    // Drops the key and deletes the encrypted file so a new key can start fresh.
    [[nodiscard]] bool clearForRecovery();
    [[nodiscard]] bool hasEncryptedFile() const;
    // Writes `events` when the cache is ready and writable.
    void save(const Events& events);

    [[nodiscard]] CachePersistenceState state() const noexcept { return m_state; }
    [[nodiscard]] bool migrationPending() const noexcept { return m_migrationPending; }

  private:
    [[nodiscard]] bool load(const LoadedCallback& onLoaded);
    [[nodiscard]] bool parse(const LoadedCallback& onLoaded, std::span<const std::uint8_t> contents);
    static std::filesystem::path cacheFilePath();
    static std::filesystem::path legacyCacheFilePath();
    void setState(CachePersistenceState state, bool migrationPending);

    security::StorageKeyProvider& m_storageKeyProvider;
    std::function<void()> m_stateChanged;
    std::optional<security::SecureKey> m_key;
    bool m_writable = false;
    CachePersistenceState m_state = CachePersistenceState::Opening;
    bool m_migrationPending = false;
  };

} // namespace calendar
