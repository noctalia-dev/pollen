#pragma once

#include "config/config_limits.h"
#include "config/file_lock.h"
#include "security/storage_key_provider.h"
#include "shell/clipboard/clipboard_thumbnailer.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct ClipboardEntry {
  std::string storageId;
  std::string payloadPath;
  std::vector<std::string> mimeTypes;
  std::string dataMimeType;
  std::vector<std::uint8_t> data;
  std::size_t byteSize = 0;
  bool payloadLoaded = true;
  std::string textPreview;
  std::chrono::system_clock::time_point capturedAt;
  bool pinned = false;

  bool isImage() const;
};

// Identifies clipboard bytes without holding them.
struct ClipboardFingerprint {
  std::size_t byteSize = 0;
  std::size_t hash = 0;

  static ClipboardFingerprint of(const std::vector<std::uint8_t>& data);
  [[nodiscard]] bool matches(const std::vector<std::uint8_t>& data) const;
  bool operator==(const ClipboardFingerprint&) const = default;
};

// The copied items: retention, pins, the size budget and the encrypted files behind them. Payloads stay on
// disk and are loaded on demand. Main thread only.
class ClipboardHistory {
public:
  using ChangeCallback = std::function<void()>;

  explicit ClipboardHistory(security::StorageKeyProvider& storageKeyProvider);

  // Pinned entries form a contiguous block at the front, then newest first.
  const std::deque<ClipboardEntry>& entries() const noexcept { return m_entries; }
  std::uint64_t changeSerial() const noexcept { return m_changeSerial; }
  void setChangeCallback(ChangeCallback callback);

  // When disabled, only the latest capture is kept, in memory.
  void setRetentionEnabled(bool enabled);
  void setMaxEntries(std::size_t maxEntries);

  // Stores a finished capture; data must be non-empty and within clipboard_mime::maxEntryBytes().
  void add(const std::string& dataMimeType, std::vector<std::string> mimeTypes, std::vector<std::uint8_t> data);
  bool promote(std::size_t index);
  bool setPinned(std::size_t index, bool pinned);
  bool remove(std::size_t index);
  // Drops unpinned entries holding bytes with this fingerprint. Returns true when anything was removed.
  bool forget(const ClipboardFingerprint& fingerprint);
  void clearUnpinned();
  void clear();

  // Picks up the storage key after the provider's state changed, and loads the stored history with it.
  void syncPersistence();
  bool hasEncryptedData() const;

  bool ensureLoaded(std::size_t index);
  void evictAllPayloads();
  std::optional<std::string> imageDataUri(std::size_t index);
  struct ImageThumbnailLookup {
    const ClipboardThumbnailer::Thumbnail* thumbnail = nullptr;
    // False when the entry cannot use the thumbnailer (not a stored raster image); use imageDataUri() then.
    bool supported = false;
  };
  // Small list preview of a stored image, decoded off the main thread. While it is pending the result has
  // supported set and no thumbnail; the thumbnail-ready callback fires once it lands.
  ImageThumbnailLookup imageThumbnail(std::size_t index, int targetPx);
  void setThumbnailReadyCallback(std::function<void()> callback);
  // Writes a plaintext copy to the runtime directory, deleted once the entry leaves the history.
  std::optional<std::string> exportForExternalTool(std::size_t index);

private:
  std::size_t pinnedCount() const noexcept;
  void trimToBudget();
  void publishChange();

  void loadPersisted();
  bool parseManifest(std::span<const std::uint8_t> contents, std::deque<ClipboardEntry>& entries) const;
  void mergePersisted(std::deque<ClipboardEntry> entries);
  bool persist();
  [[nodiscard]] bool loadPayload(ClipboardEntry& entry);

  std::deque<ClipboardEntry> m_entries;
  std::uint64_t m_changeSerial = 0;
  bool m_retention = true;
  std::size_t m_maxEntries = static_cast<std::size_t>(pollen::desktop::config::kClipboardHistoryDefaultEntries);
  security::StorageKeyProvider& m_storageKeyProvider;
  // Held by the one process that may use the stored history; saving deletes payloads it does not know about.
  FileLock m_storageLock;
  std::optional<security::SecureKey> m_dataKey;
  // The stored history was read, or there is none, so saving cannot lose it.
  bool m_writable = false;
  // Plaintext copies made for other apps, by storage id.
  std::unordered_map<std::string, std::string> m_exports;
  ClipboardThumbnailer m_thumbnailer;
  ChangeCallback m_changeCallback;
};
