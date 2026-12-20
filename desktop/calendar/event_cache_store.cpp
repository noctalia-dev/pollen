#include "calendar/event_cache_store.h"

#include "calendar/calendar_cache.h"
#include "core/log.h"

#include <cstdlib>

namespace {

  constexpr Logger kLog("calendar");
  constexpr std::size_t kMaxCacheBytes = 32U * 1024U * 1024U;

} // namespace

namespace calendar {

  EventCacheStore::EventCacheStore(security::StorageKeyProvider& storageKeyProvider, std::function<void()> stateChanged)
      : m_storageKeyProvider(storageKeyProvider), m_stateChanged(std::move(stateChanged)) {}

  void EventCacheStore::sync(const LoadedCallback& onLoaded) {
    m_key.reset();
    m_writable = false;
    setState(CachePersistenceState::Opening, m_migrationPending);
    if (m_storageKeyProvider.state() == security::StorageKeyState::Ready) {
      auto key = m_storageKeyProvider.deriveKey(security::StorageKeyPurpose::CalendarEvents);
      if (!key.has_value()) {
        setState(CachePersistenceState::BackendError, m_migrationPending);
        return;
      }
      m_key = std::move(*key);
      if (!load(onLoaded) && m_state == CachePersistenceState::Opening) {
        setState(CachePersistenceState::BackendError, m_migrationPending);
      }

      return;
    }

    CachePersistenceState state = CachePersistenceState::BackendError;
    switch (m_storageKeyProvider.state()) {
    case security::StorageKeyState::Opening:
      state = CachePersistenceState::Opening;
      break;
    case security::StorageKeyState::Unavailable:
      state = CachePersistenceState::Unavailable;
      break;
    case security::StorageKeyState::Cancelled:
      state = CachePersistenceState::Cancelled;
      break;
    case security::StorageKeyState::DeniedOrLocked:
      state = CachePersistenceState::DeniedOrLocked;
      break;
    case security::StorageKeyState::MissingKey:
      state = CachePersistenceState::MissingKey;
      break;
    case security::StorageKeyState::Ready:
    case security::StorageKeyState::BackendError:
      break;
    }
    setState(state, m_migrationPending);
  }

  bool EventCacheStore::clearForRecovery() {
    m_key.reset();
    m_writable = false;
    std::error_code ec;
    std::filesystem::remove(cacheFilePath(), ec);
    if (ec) {
      kLog.warn("failed to remove encrypted calendar cache during recovery");
      setState(CachePersistenceState::BackendError, m_migrationPending);
      return false;
    }
    setState(CachePersistenceState::Opening, m_migrationPending);
    return true;
  }

  bool EventCacheStore::hasEncryptedFile() const {
    std::error_code ec;
    const bool exists = std::filesystem::exists(cacheFilePath(), ec);
    return !ec && exists;
  }

  bool EventCacheStore::load(const LoadedCallback& onLoaded) {
    if (!m_key.has_value()) {
      return false;
    }

    if (!cache::secureExisting(cacheFilePath())) {
      kLog.warn("failed to secure encrypted calendar cache");
      return false;
    }
    const auto encrypted = cache::readEncrypted(cacheFilePath(), *m_key, kMaxCacheBytes);
    if (encrypted.status == security::EncryptedReadStatus::Success) {
      if (!parse(onLoaded, encrypted.plaintext)) {
        setState(CachePersistenceState::RecoveryRequired, m_migrationPending);
        return false;
      }
      const std::filesystem::path legacyPath = legacyCacheFilePath();
      std::error_code ec;
      const bool legacyExists = std::filesystem::exists(legacyPath, ec);
      if (ec) {
        return false;
      }
      if (legacyExists && (!std::filesystem::remove(legacyPath, ec) || ec)) {
        setState(CachePersistenceState::Opening, true);
        kLog.warn("failed to remove plaintext calendar cache after authenticated encrypted reload");
        return false;
      }
      m_writable = true;
      setState(CachePersistenceState::Ready, false);
      return true;
    }
    if (encrypted.status != security::EncryptedReadStatus::NotFound) {
      kLog.warn("failed to authenticate or read encrypted calendar cache");
      if (encrypted.status != security::EncryptedReadStatus::IoError) {
        setState(CachePersistenceState::RecoveryRequired, m_migrationPending);
      }
      return false;
    }

    const std::filesystem::path legacyPath = legacyCacheFilePath();
    if (!cache::secureExisting(legacyPath)) {
      kLog.warn("failed to secure plaintext calendar cache before migration");
      return false;
    }
    const auto legacy = cache::readLegacy(legacyPath, kMaxCacheBytes);
    if (legacy.status == cache::LegacyReadStatus::NotFound) {
      m_writable = true;
      setState(CachePersistenceState::Ready, false);
      return true;
    }
    setState(CachePersistenceState::Opening, true);
    if (legacy.status != cache::LegacyReadStatus::Success || !parse(onLoaded, legacy.contents)) {
      kLog.warn("failed to read plaintext calendar cache for encryption");
      return false;
    }

    const std::string_view contents(reinterpret_cast<const char*>(legacy.contents.data()), legacy.contents.size());
    if (!cache::writeEncrypted(cacheFilePath(), contents, *m_key)) {
      kLog.warn("failed to encrypt plaintext calendar cache");
      return false;
    }
    m_storageKeyProvider.noteEncryptedDataExists();

    std::error_code ec;
    if (!std::filesystem::remove(legacyPath, ec) || ec) {
      kLog.warn("failed to remove plaintext calendar cache after encryption");
      return false;
    }
    m_writable = true;
    setState(CachePersistenceState::Ready, false);
    return true;
  }

  bool EventCacheStore::parse(const LoadedCallback& onLoaded, std::span<const std::uint8_t> contents) {
    try {
      onLoaded(cache::parseEvents(std::string_view(reinterpret_cast<const char*>(contents.data()), contents.size())));
      return true;
    } catch (const std::exception& e) {
      kLog.warn("failed to load calendar cache: {}", e.what());
      return false;
    }
  }

  void EventCacheStore::save(const Events& events) {
    if (!m_writable || !m_key.has_value() || m_state != CachePersistenceState::Ready) {
      return;
    }

    const std::string contents = cache::serializeEvents(events);
    if (!cache::writeEncrypted(cacheFilePath(), contents, *m_key)) {
      kLog.warn("failed to write encrypted calendar cache");
      m_writable = false;
      setState(CachePersistenceState::BackendError, m_migrationPending);
    } else {
      m_storageKeyProvider.noteEncryptedDataExists();
    }
  }

  std::filesystem::path EventCacheStore::cacheFilePath() {
    const char* xdgCache = std::getenv("XDG_CACHE_HOME");
    std::filesystem::path base;
    if (xdgCache != nullptr && xdgCache[0] != '\0') {
      base = xdgCache;
    } else if (const char* home = std::getenv("HOME"); home != nullptr) {
      base = std::filesystem::path(home) / ".cache";
    } else {
      base = "/tmp";
    }
    return base / "noctalia" / "calendar" / "events.enc";
  }

  std::filesystem::path EventCacheStore::legacyCacheFilePath() {
    std::filesystem::path path = cacheFilePath();
    path.replace_filename("events.json");
    return path;
  }

  void EventCacheStore::setState(CachePersistenceState state, bool migrationPending) {
    if (m_state == state && m_migrationPending == migrationPending) {
      return;
    }
    m_state = state;
    m_migrationPending = migrationPending;
    if (m_stateChanged) {
      m_stateChanged();
    }
  }

} // namespace calendar
