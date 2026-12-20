#pragma once

#include "notification/notification.h"
#include "security/encrypted_file_store.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <optional>

namespace security {
  class StorageKeyProvider;
}

inline constexpr std::size_t kNotificationHistoryMaxEntries = 100;

bool secureNotificationHistory(const std::filesystem::path& path);

bool loadNotificationHistoryFromFile(
    const std::filesystem::path& path, std::deque<NotificationHistoryEntry>& out, std::uint32_t& outNextId,
    std::uint64_t& outChangeSerial, const security::SecureKey& key
);

bool saveNotificationHistoryToFile(
    const std::filesystem::path& path, const std::deque<NotificationHistoryEntry>& entries, std::uint32_t nextId,
    std::uint64_t changeSerial, const security::SecureKey& key
);

// Whether a notification belongs in history: external (or opted in), not low urgency, not transient.
[[nodiscard]] bool
shouldTrackHistory(NotificationOrigin origin, Urgency urgency, bool transient, bool persistInHistory) noexcept;

// The encrypted notification history file: key derivation from the storage key provider, loading,
// saving and recovery.
class NotificationHistoryStore {
public:
  struct Loaded {
    std::deque<NotificationHistoryEntry> entries;
    std::uint32_t nextId = 1;
    std::uint64_t changeSerial = 0;
  };

  // Derives the history key when the provider is ready; a missing key flags recovery.
  void attach(security::StorageKeyProvider& provider);
  // The saved history, or nullopt when there is no key, no file to secure, or it fails to decrypt
  // (which flags recovery and keeps the file).
  [[nodiscard]] std::optional<Loaded> load();
  void save(const std::deque<NotificationHistoryEntry>& entries, std::uint32_t nextId, std::uint64_t changeSerial);
  [[nodiscard]] bool hasEncryptedFile() const;
  // Drops the key and deletes the history, its legacy files and stored images.
  [[nodiscard]] bool clearFiles();
  void retry();

  [[nodiscard]] bool writable() const noexcept { return m_writable; }
  [[nodiscard]] bool needsRecovery() const noexcept { return m_needsRecovery; }

private:
  security::StorageKeyProvider* m_provider = nullptr;
  std::optional<security::SecureKey> m_key;
  bool m_writable = false;
  bool m_needsRecovery = false;
};

// Prepends the restored history to this session's: drops entries history no longer tracks, renumbers
// restored ids after `nextId` when the session already has notifications, and caps the length.
// Advances `nextId` and `changeSerial` past both.
[[nodiscard]] std::deque<NotificationHistoryEntry> mergeRestoredHistory(
    NotificationHistoryStore::Loaded restored, std::deque<NotificationHistoryEntry> session, bool hasLiveNotifications,
    std::uint32_t& nextId, std::uint64_t& changeSerial
);
