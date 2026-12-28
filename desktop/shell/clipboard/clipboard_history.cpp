#include "shell/clipboard/clipboard_history.h"

#include "config/atomic_file.h"
#include "core/log.h"
#include "security/encrypted_file_store.h"
#include "shell/clipboard/clipboard_mime.h"
#include "util/file_utils.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <memory>
#include <nlohmann/json.hpp>
#include <sodium.h>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace {

  constexpr std::size_t kMinHistoryMaxEntries =
      static_cast<std::size_t>(pollen::desktop::config::kClipboardHistoryMinEntries);
  constexpr std::size_t kMaxHistoryMaxEntries =
      static_cast<std::size_t>(pollen::desktop::config::kClipboardHistoryMaxEntries);
  // Sized against the per-entry image limit rather than against text: at 64 MiB,
  // two full-screen screenshots filled the entire budget and evicted every text
  // entry behind them.
  constexpr std::size_t kMaxHistoryBytes = 256U * 1024U * 1024U;
  constexpr std::size_t kMaxManifestBytes = 16U * 1024U * 1024U;
  constexpr std::size_t kPreviewBytes = 200;
  constexpr std::string_view kManifestPurpose = "clipboard-manifest-v1";
  constexpr std::string_view kPayloadPurpose = "clipboard-payload-v1";

  constexpr Logger kLog("clipboard");
  std::uint64_t gStorageCounter = 0;

  void secureFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (!FileUtils::setPrivateFilePermissions(path, ec)) {
      kLog.warn("failed to secure clipboard storage path {}: {}", path.string(), ec.message());
    }
  }

  void secureDirectory(const std::filesystem::path& path) {
    std::error_code ec;
    if (!FileUtils::setPrivateDirectoryPermissions(path, ec)) {
      kLog.warn("failed to secure clipboard storage path {}: {}", path.string(), ec.message());
    }
  }

  void secureClipboardStorage(const std::filesystem::path& root) {
    namespace fs = std::filesystem;

    std::error_code ec;
    if (!fs::exists(root, ec)) {
      if (ec) {
        kLog.warn("failed to inspect clipboard storage {}: {}", root.string(), ec.message());
      }
      return;
    }

    secureDirectory(root);
    fs::recursive_directory_iterator current(root, fs::directory_options::skip_permission_denied, ec);
    const fs::recursive_directory_iterator end;
    while (!ec && current != end) {
      const fs::file_status status = current->status(ec);
      if (ec) {
        break;
      }
      if (fs::is_directory(status)) {
        secureDirectory(current->path());
      } else if (fs::is_regular_file(status)) {
        secureFile(current->path());
      }
      current.increment(ec);
    }
    if (ec) {
      kLog.warn("failed to inspect clipboard storage {}: {}", root.string(), ec.message());
    }
  }

  void ensurePrivateDirectory(const std::filesystem::path& path) {
    std::error_code ec;
    if (!FileUtils::createPrivateDirectories(path, ec)) {
      throw std::filesystem::filesystem_error("failed to create private clipboard directory", path, ec);
    }
  }

  std::string_view binaryView(const std::vector<std::uint8_t>& data) {
    return {reinterpret_cast<const char*>(data.data()), data.size()};
  }

  std::string exportExtensionForEntry(const ClipboardEntry& entry) {
    std::string extension(clipboard_mime::imageFileExtension(entry.dataMimeType));
    if (extension != ".img") {
      return extension;
    }

    for (const auto& mimeType : entry.mimeTypes) {
      extension = clipboard_mime::imageFileExtension(mimeType);
      if (extension != ".img") {
        return extension;
      }
    }
    return extension;
  }

  std::string stateDirectory() {
    const std::string dir = FileUtils::stateDir();
    if (!dir.empty()) {
      return dir + "/clipboard";
    }
    return "/tmp/pollen-clipboard";
  }

  std::string manifestPath() { return stateDirectory() + "/index.enc"; }

  std::string entriesDirectory() { return stateDirectory() + "/entries"; }

  std::string payloadPathForId(std::string_view storageId) {
    return entriesDirectory() + "/" + std::string(storageId) + ".enc";
  }

  bool isValidStorageId(std::string_view storageId) {
    return !storageId.empty() && storageId.size() <= 128 && std::ranges::all_of(storageId, [](char ch) {
      return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_';
    });
  }

  std::string generateStorageId() {
    const auto now =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    return std::to_string(now) + "-" + std::to_string(++gStorageCounter);
  }

  bool isEmptyTextPayload(const std::vector<std::uint8_t>& data) {
    bool sawContent = false;
    for (std::uint8_t byte : data) {
      if (byte == 0) {
        continue;
      }
      if (byte == ' ' || byte == '\n' || byte == '\r' || byte == '\t' || byte == '\f' || byte == '\v') {
        continue;
      }
      sawContent = true;
      break;
    }
    return !sawContent;
  }

  std::string buildTextPreview(const std::vector<std::uint8_t>& data) {
    const std::size_t limit = std::min<std::size_t>(data.size(), kPreviewBytes);
    // Forward-scan to find the last complete UTF-8 sequence within the byte limit.
    std::size_t safeSize = 0;
    std::size_t i = 0;
    while (i < limit) {
      const auto b = static_cast<uint8_t>(data[i]);
      std::size_t seqLen = 1;
      if ((b & 0x80) == 0) {
        seqLen = 1;
      } else if ((b & 0xE0) == 0xC0) {
        seqLen = 2;
      } else if ((b & 0xF0) == 0xE0) {
        seqLen = 3;
      } else if ((b & 0xF8) == 0xF0) {
        seqLen = 4;
      }
      if (i + seqLen > limit) {
        break;
      }
      safeSize = i + seqLen;
      i += seqLen;
    }
    std::string preview(reinterpret_cast<const char*>(data.data()), safeSize);
    std::ranges::replace(preview, '\n', ' ');
    std::ranges::replace(preview, '\r', ' ');
    std::ranges::replace(preview, '\t', ' ');
    return preview;
  }

  void evictPayload(ClipboardEntry& entry) {
    if (entry.data.empty() || entry.payloadPath.empty()) {
      return;
    }
    entry.data.clear();
    entry.data.shrink_to_fit();
    entry.payloadLoaded = false;
  }

} // namespace

bool ClipboardEntry::isImage() const {
  return std::ranges::any_of(mimeTypes, [](const std::string& mimeType) { return mimeType.starts_with("image/"); });
}

ClipboardFingerprint ClipboardFingerprint::of(const std::vector<std::uint8_t>& data) {
  const std::string_view bytes(reinterpret_cast<const char*>(data.data()), data.size());
  return {.byteSize = data.size(), .hash = std::hash<std::string_view>{}(bytes)};
}

bool ClipboardFingerprint::matches(const std::vector<std::uint8_t>& data) const {
  return data.size() == byteSize && of(data) == *this;
}

ClipboardHistory::ClipboardHistory(security::StorageKeyProvider& storageKeyProvider)
    : m_storageKeyProvider(storageKeyProvider) {}

void ClipboardHistory::setChangeCallback(ChangeCallback callback) { m_changeCallback = std::move(callback); }

void ClipboardHistory::publishChange() {
  ++m_changeSerial;
  std::erase_if(m_exports, [this](const auto& exported) {
    if (std::ranges::contains(m_entries, exported.first, &ClipboardEntry::storageId)) {
      return false;
    }
    std::error_code ec;
    if (!std::filesystem::remove(exported.second, ec) && ec) {
      kLog.warn("failed to delete exported clipboard image: {}", ec.message());
    }
    return true;
  });
  if (m_changeCallback) {
    m_changeCallback();
  }
}

void ClipboardHistory::setRetentionEnabled(bool enabled) {
  if (m_retention == enabled) {
    return;
  }
  m_retention = enabled;

  if (enabled) {
    if (m_dataKey.has_value()) {
      loadPersisted();
    }
  } else {
    // Keep only the most recent unpinned entry in memory; drop pins and
    // older/persisted history.
    std::deque<ClipboardEntry> live;
    for (auto& entry : m_entries) {
      if (!entry.pinned) {
        live.push_back(std::move(entry));
        break;
      }
    }
    m_entries = std::move(live);
  }

  publishChange();
}

void ClipboardHistory::setMaxEntries(std::size_t maxEntries) {
  maxEntries = std::clamp(maxEntries, kMinHistoryMaxEntries, kMaxHistoryMaxEntries);
  if (m_maxEntries == maxEntries) {
    return;
  }
  m_maxEntries = maxEntries;
  if (!m_retention) {
    return;
  }
  trimToBudget();
  publishChange();
}

std::size_t ClipboardHistory::pinnedCount() const noexcept {
  std::size_t count = 0;
  while (count < m_entries.size() && m_entries[count].pinned) {
    ++count;
  }
  return count;
}

void ClipboardHistory::add(
    const std::string& dataMimeType, std::vector<std::string> mimeTypes, std::vector<std::uint8_t> data
) {
  const bool isText = clipboard_mime::isText(dataMimeType);
  if (isText && isEmptyTextPayload(data)) {
    return;
  }

  ClipboardEntry entry;
  entry.storageId = generateStorageId();
  entry.payloadPath = payloadPathForId(entry.storageId);
  entry.mimeTypes = std::move(mimeTypes);
  entry.dataMimeType = dataMimeType;
  entry.data = std::move(data);
  entry.byteSize = entry.data.size();
  entry.capturedAt = std::chrono::system_clock::now();
  if (isText) {
    entry.textPreview = buildTextPreview(entry.data);
  }

  if (!m_retention) {
    // History is disabled: retain only the latest capture in memory and never
    // persist. Ignore the self-copy echo of unchanged content to avoid
    // needless churn.
    if (!m_entries.empty()
        && m_entries.front().byteSize == entry.byteSize
        && m_entries.front().data == entry.data
        && m_entries.front().dataMimeType == entry.dataMimeType) {
      return;
    }
    m_entries.clear();
    m_entries.push_back(std::move(entry));
    publishChange();
    return;
  }

  // Pinned entries form a contiguous block at the front; new captures join the
  // top of the unpinned region just below it.
  const std::size_t insertAt = pinnedCount();

  // Dedup against the most recent capture (the first unpinned entry) and
  // against every pinned entry. The latter matters because copying/actioning a
  // pinned entry echoes its content back as a fresh selection, which would
  // otherwise reappear as a duplicate unpinned entry at the top.
  auto matchesExisting = [&](ClipboardEntry& current) {
    const bool currentWasLoaded = current.payloadLoaded;
    bool samePayload = false;
    if (current.byteSize == entry.byteSize) {
      const bool currentLoaded = current.payloadLoaded || loadPayload(current);
      samePayload = currentLoaded && current.data == entry.data;
      if (!currentWasLoaded) {
        evictPayload(current);
      }
    }
    const bool sameMime = current.dataMimeType == entry.dataMimeType;
    const bool equivalentText =
        clipboard_mime::isText(current.dataMimeType) && clipboard_mime::isText(entry.dataMimeType);
    return samePayload && (sameMime || equivalentText);
  };

  for (std::size_t i = 0; i < insertAt && i < m_entries.size(); ++i) {
    if (matchesExisting(m_entries[i])) {
      return;
    }
  }
  if (insertAt < m_entries.size() && matchesExisting(m_entries[insertAt])) {
    return;
  }

  m_entries.insert(m_entries.begin() + static_cast<std::ptrdiff_t>(insertAt), std::move(entry));
  trimToBudget();

  // Trimming can take the entry that was just inserted straight back out, when
  // that entry alone does not fit the budget, so the slot cannot be indexed
  // unconditionally afterwards.
  const bool entryKept = insertAt < m_entries.size();
  const bool persisted = persist();
  if (persisted && entryKept) {
    evictPayload(m_entries[insertAt]);
  }
  const std::string latestMime =
      !entryKept || m_entries[insertAt].mimeTypes.empty() ? "" : m_entries[insertAt].mimeTypes.front();
  kLog.debug("clipboard history entries={} latest_mime={}", m_entries.size(), latestMime);
  publishChange();
}

bool ClipboardHistory::promote(std::size_t index) {
  if (index >= m_entries.size()) {
    return false;
  }
  // Pinned entries keep their position in the pinned block; copying one must
  // not reorder the user's pins.
  if (m_entries[index].pinned) {
    return true;
  }

  // Unpinned entries move to the top of the unpinned region (just below the
  // contiguous pinned block at the front).
  const std::size_t target = pinnedCount();
  if (index == target) {
    return true;
  }

  ClipboardEntry entry = std::move(m_entries[index]);
  m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(index));
  entry.capturedAt = std::chrono::system_clock::now();
  m_entries.insert(m_entries.begin() + static_cast<std::ptrdiff_t>(target), std::move(entry));
  persist();
  publishChange();
  return true;
}

bool ClipboardHistory::setPinned(std::size_t index, bool pinned) {
  if (index >= m_entries.size()) {
    return false;
  }
  if (m_entries[index].pinned == pinned) {
    return true;
  }

  ClipboardEntry entry = std::move(m_entries[index]);
  m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(index));
  entry.pinned = pinned;

  if (pinned) {
    // Most-recently-pinned first: new pins go to the very front.
    m_entries.push_front(std::move(entry));
  } else {
    // Unpinned entries return to the top of the unpinned region, just below
    // the remaining pinned block.
    const std::size_t target = pinnedCount();
    m_entries.insert(m_entries.begin() + static_cast<std::ptrdiff_t>(target), std::move(entry));
  }

  persist();
  publishChange();
  return true;
}

bool ClipboardHistory::remove(std::size_t index) {
  if (index >= m_entries.size()) {
    return false;
  }
  m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(index));
  persist();
  publishChange();
  return true;
}

bool ClipboardHistory::forget(const ClipboardFingerprint& fingerprint) {
  bool removed = false;
  for (std::size_t i = m_entries.size(); i-- > 0;) {
    ClipboardEntry& entry = m_entries[i];
    if (entry.pinned
        || entry.byteSize != fingerprint.byteSize
        || !loadPayload(entry)
        || !fingerprint.matches(entry.data)) {
      continue;
    }
    removed |= remove(i);
  }
  return removed;
}

void ClipboardHistory::clearUnpinned() {
  const std::size_t firstUnpinned = pinnedCount();
  if (firstUnpinned >= m_entries.size()) {
    return;
  }

  m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(firstUnpinned), m_entries.end());
  persist();
  publishChange();
}

void ClipboardHistory::clear() {
  if (m_entries.empty()) {
    return;
  }
  m_entries.clear();
  // Clearing everything is also how an unreadable stored history is given up.
  m_writable = true;
  persist();
  publishChange();
}

void ClipboardHistory::trimToBudget() {
  // Pinned entries are exempt from the budget and do not count toward it.
  // Only the unpinned tail is trimmed; since the pinned block is contiguous at
  // the front, the back is always unpinned while any unpinned entry remains.
  std::size_t unpinnedCount = 0;
  std::size_t unpinnedBytes = 0;
  for (const auto& entry : m_entries) {
    if (!entry.pinned) {
      ++unpinnedCount;
      unpinnedBytes += entry.byteSize;
    }
  }

  const auto eraseAt = [this, &unpinnedCount, &unpinnedBytes](std::size_t index) {
    unpinnedBytes -= m_entries[index].byteSize;
    --unpinnedCount;
    m_entries.erase(m_entries.begin() + static_cast<std::ptrdiff_t>(index));
  };

  // Oldest first, since entries are inserted at the front of the unpinned run.
  const auto oldestUnpinnedImage = [this] -> std::optional<std::size_t> {
    for (std::size_t i = m_entries.size(); i-- > 0;) {
      if (!m_entries[i].pinned && m_entries[i].isImage()) {
        return i;
      }
    }
    return std::nullopt;
  };

  while (!m_entries.empty() && !m_entries.back().pinned) {
    // Too many items is about how far back the history reaches, so it drops the
    // oldest whatever it is.
    if (unpinnedCount > m_maxEntries) {
      eraseAt(m_entries.size() - 1);
      continue;
    }

    // Byte pressure is a different problem with a different cause: text entries
    // are kilobytes, so the budget is only ever exhausted by images. Dropping
    // the oldest image instead of the oldest entry keeps a screenshot from
    // evicting a day of copied snippets. Falls back to the oldest entry when no
    // unpinned image is left, so this always terminates.
    if (unpinnedBytes > kMaxHistoryBytes) {
      eraseAt(oldestUnpinnedImage().value_or(m_entries.size() - 1));
      continue;
    }

    break;
  }
}

void ClipboardHistory::syncPersistence() {
  m_dataKey.reset();
  m_writable = false;
  if (m_storageKeyProvider.state() != security::StorageKeyState::Ready) {
    return;
  }
  std::error_code ec;
  if (!FileUtils::createPrivateDirectories(stateDirectory(), ec)) {
    kLog.warn("failed to create clipboard storage {}: {}", stateDirectory(), ec.message());
  }
  if (!m_storageLock.acquire(stateDirectory() + "/lock")) {
    kLog.warn("clipboard storage is in use by another pollen-desktop; keeping this session's history in memory");
    return;
  }
  // Earlier versions left plaintext exports next to the encrypted history.
  std::filesystem::remove_all(stateDirectory() + "/exports", ec);
  m_dataKey = m_storageKeyProvider.deriveKey(security::StorageKeyPurpose::ClipboardHistory);
  if (m_dataKey.has_value()) {
    loadPersisted();
  }
}

bool ClipboardHistory::hasEncryptedData() const {
  std::error_code ec;
  const bool exists = std::filesystem::exists(manifestPath(), ec);
  return !ec && exists;
}

void ClipboardHistory::loadPersisted() {
  // A stored history that cannot be read stays untouched: this session's copies must not replace it.
  m_writable = false;
  secureClipboardStorage(stateDirectory());

  std::error_code ec;
  if (!std::filesystem::exists(manifestPath(), ec)) {
    if (ec) {
      kLog.warn("failed to inspect encrypted clipboard manifest: {}", ec.message());
      return;
    }
    m_writable = true;
    return;
  }

  const auto result = security::readEncryptedFile(
      manifestPath(), *m_dataKey,
      security::EncryptionContext{.purpose = std::string(kManifestPurpose), .objectId = "index"}, kMaxManifestBytes
  );
  if (!result.succeeded()) {
    kLog.warn(
        "failed to decrypt clipboard manifest (status={}); not saving history until it is cleared",
        static_cast<int>(result.status)
    );
    return;
  }

  std::deque<ClipboardEntry> entries;
  if (!parseManifest(result.plaintext, entries)) {
    kLog.warn("decrypted clipboard manifest is invalid; not saving history until it is cleared");
    return;
  }

  m_writable = true;
  if (m_retention) {
    mergePersisted(std::move(entries));
    trimToBudget();
    publishChange();
  }

  kLog.info("loaded encrypted clipboard history");
}

bool ClipboardHistory::parseManifest(
    std::span<const std::uint8_t> contents, std::deque<ClipboardEntry>& entries
) const {
  try {
    const nlohmann::json json = nlohmann::json::parse(contents.begin(), contents.end());
    if (!json.is_object() || !json.contains("entries") || !json.at("entries").is_array()) {
      return false;
    }

    std::size_t totalBytes = 0;
    std::unordered_set<std::string> ids;
    for (const auto& item : json.at("entries")) {
      if (!item.is_object()) {
        return false;
      }

      ClipboardEntry entry;
      entry.storageId = item.at("id").get<std::string>();
      entry.mimeTypes = item.at("mime_types").get<std::vector<std::string>>();
      entry.dataMimeType = item.at("data_mime_type").get<std::string>();
      entry.textPreview = item.value("text_preview", "");
      entry.byteSize = item.at("byte_size").get<std::size_t>();
      entry.pinned = item.value("pinned", false);
      entry.payloadLoaded = false;

      const auto capturedAtMs = item.value("captured_at_ms", std::int64_t{0});
      entry.capturedAt = std::chrono::system_clock::time_point(std::chrono::milliseconds(capturedAtMs));

      if (!isValidStorageId(entry.storageId)
          || !ids.insert(entry.storageId).second
          || entry.dataMimeType.empty()
          || entry.byteSize == 0
          || entry.byteSize > clipboard_mime::maxEntryBytes(entry.dataMimeType)
          || totalBytes > std::numeric_limits<std::size_t>::max() - entry.byteSize) {
        return false;
      }
      totalBytes += entry.byteSize;
      entry.payloadPath = payloadPathForId(entry.storageId);
      entries.push_back(std::move(entry));
    }

    std::ranges::stable_partition(entries, [](const ClipboardEntry& entry) { return entry.pinned; });
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

void ClipboardHistory::mergePersisted(std::deque<ClipboardEntry> entries) {
  std::unordered_set<std::string> activeIds;
  activeIds.reserve(m_entries.size() + entries.size());
  for (const auto& entry : m_entries) {
    activeIds.insert(entry.storageId);
  }

  for (auto& entry : entries) {
    if (!activeIds.insert(entry.storageId).second) {
      continue;
    }
    if (entry.pinned) {
      m_entries.insert(m_entries.begin() + static_cast<std::ptrdiff_t>(pinnedCount()), std::move(entry));
    } else {
      m_entries.push_back(std::move(entry));
    }
  }
}

bool ClipboardHistory::persist() {
  if (!m_retention || !m_writable || !m_dataKey.has_value()) {
    return false;
  }

  namespace fs = std::filesystem;

  try {
    ensurePrivateDirectory(stateDirectory());
    ensurePrivateDirectory(entriesDirectory());

    nlohmann::json entries = nlohmann::json::array();
    std::unordered_set<std::string> activeStorageIds;
    activeStorageIds.reserve(m_entries.size());

    for (auto& entry : m_entries) {
      activeStorageIds.insert(entry.storageId);
      if (entry.payloadLoaded
          && !entry.data.empty()
          && !security::writeEncryptedFile(
              entry.payloadPath, entry.data, *m_dataKey,
              security::EncryptionContext{
                  .purpose = std::string(kPayloadPurpose),
                  .objectId = entry.storageId,
              }
          )) {
        throw std::runtime_error("failed to write clipboard payload");
      }

      const auto capturedAtMs =
          std::chrono::duration_cast<std::chrono::milliseconds>(entry.capturedAt.time_since_epoch()).count();
      entries.push_back({
          {"id", entry.storageId},
          {"mime_types", entry.mimeTypes},
          {"data_mime_type", entry.dataMimeType},
          {"text_preview", entry.textPreview},
          {"byte_size", entry.byteSize},
          {"captured_at_ms", capturedAtMs},
          {"pinned", entry.pinned},
      });
    }

    const fs::path manifest(manifestPath());
    const std::string manifestContent = nlohmann::json{{"entries", entries}}.dump(2);
    const auto manifestBytes =
        std::span(reinterpret_cast<const std::uint8_t*>(manifestContent.data()), manifestContent.size());
    if (!security::writeEncryptedFile(
            manifest, manifestBytes, *m_dataKey,
            security::EncryptionContext{.purpose = std::string(kManifestPurpose), .objectId = "index"}
        )) {
      throw std::runtime_error("failed to write clipboard manifest");
    }
    m_storageKeyProvider.noteEncryptedDataExists();

    const fs::path entriesDir(entriesDirectory());
    if (fs::exists(entriesDir)) {
      for (const auto& dirEntry : fs::directory_iterator(entriesDir)) {
        if (dirEntry.is_regular_file()
            && dirEntry.path().extension() == ".enc"
            && !activeStorageIds.contains(dirEntry.path().stem().string())) {
          fs::remove(dirEntry.path());
        }
      }
    }
    return true;
  } catch (const std::exception& e) {
    kLog.warn("failed to persist clipboard history: {}", e.what());
    return false;
  }
}

bool ClipboardHistory::loadPayload(ClipboardEntry& entry) {
  if (entry.payloadLoaded) {
    return !entry.data.empty();
  }
  if (!m_dataKey.has_value()) {
    return false;
  }

  auto result = security::readEncryptedFile(
      entry.payloadPath, *m_dataKey,
      security::EncryptionContext{
          .purpose = std::string(kPayloadPurpose),
          .objectId = entry.storageId,
      },
      clipboard_mime::maxEntryBytes(entry.dataMimeType)
  );
  if (!result.succeeded() || result.plaintext.empty() || result.plaintext.size() != entry.byteSize) {
    if (result.status != security::EncryptedReadStatus::NotFound) {
      kLog.warn("failed to decrypt clipboard payload {} (status={})", entry.storageId, static_cast<int>(result.status));
    }
    return false;
  }

  entry.data = std::move(result.plaintext);
  entry.payloadLoaded = true;
  if (entry.textPreview.empty() && clipboard_mime::isText(entry.dataMimeType)) {
    entry.textPreview = buildTextPreview(entry.data);
  }
  return true;
}

bool ClipboardHistory::ensureLoaded(std::size_t index) {
  if (index >= m_entries.size()) {
    return false;
  }
  return loadPayload(m_entries[index]);
}

void ClipboardHistory::evictAllPayloads() {
  if (m_dataKey.has_value()) {
    for (auto& entry : m_entries) {
      std::error_code ec;
      if (std::filesystem::is_regular_file(entry.payloadPath, ec)) {
        evictPayload(entry);
      }
    }
  }
  m_thumbnailer.clear();
}

std::optional<std::string> ClipboardHistory::imageDataUri(std::size_t index) {
  if (index >= m_entries.size() || !m_entries[index].isImage() || !loadPayload(m_entries[index])) {
    return std::nullopt;
  }

  const ClipboardEntry& entry = m_entries[index];
  const std::size_t encodedSize = sodium_base64_encoded_len(entry.data.size(), sodium_base64_VARIANT_ORIGINAL);
  std::string source = "data:application/octet-stream;base64,";
  const std::size_t prefixSize = source.size();
  source.resize(prefixSize + encodedSize);
  if (sodium_bin2base64(
          source.data() + static_cast<std::ptrdiff_t>(prefixSize), encodedSize, entry.data.data(), entry.data.size(),
          sodium_base64_VARIANT_ORIGINAL
      )
      == nullptr) {
    return std::nullopt;
  }
  source.resize(prefixSize + std::char_traits<char>::length(source.c_str() + static_cast<std::ptrdiff_t>(prefixSize)));
  return source;
}

ClipboardHistory::ImageThumbnailLookup ClipboardHistory::imageThumbnail(std::size_t index, int targetPx) {
  if (index >= m_entries.size() || targetPx <= 0) {
    return {};
  }
  const ClipboardEntry& entry = m_entries[index];
  if (!entry.isImage() || entry.dataMimeType == "image/svg+xml" || !m_dataKey.has_value()) {
    return {};
  }
  if (const auto* thumbnail = m_thumbnailer.find(entry.storageId, targetPx); thumbnail != nullptr) {
    return {.thumbnail = thumbnail, .supported = true};
  }
  if (m_thumbnailer.queued(entry.storageId, targetPx)) {
    return {.supported = true};
  }
  if (m_thumbnailer.failed(entry.storageId, targetPx)) {
    return {};
  }
  std::error_code ec;
  if (!std::filesystem::is_regular_file(entry.payloadPath, ec)) {
    return {};
  }
  auto key = security::SecureKey::fromBytes(m_dataKey->bytes());
  if (!key.has_value()) {
    return {};
  }
  m_thumbnailer.request({
      .storageId = entry.storageId,
      .payloadPath = entry.payloadPath,
      .maxBytes = clipboard_mime::maxEntryBytes(entry.dataMimeType),
      .targetPx = targetPx,
      .key = std::make_shared<const security::SecureKey>(std::move(*key)),
      .context = security::EncryptionContext{
          .purpose = std::string(kPayloadPurpose),
          .objectId = entry.storageId,
      },
  });
  return {.supported = true};
}

void ClipboardHistory::setThumbnailReadyCallback(std::function<void()> callback) {
  m_thumbnailer.setReadyCallback(std::move(callback));
}

std::optional<std::string> ClipboardHistory::exportForExternalTool(std::size_t index) {
  namespace fs = std::filesystem;

  if (index >= m_entries.size()) {
    return std::nullopt;
  }

  ClipboardEntry& entry = m_entries[index];
  if (!entry.isImage()) {
    return std::nullopt;
  }

  const char* runtime = std::getenv("XDG_RUNTIME_DIR");
  if (runtime == nullptr || *runtime == '\0') {
    kLog.warn("failed to export clipboard image: XDG_RUNTIME_DIR is not set");
    return std::nullopt;
  }

  const bool wasLoaded = entry.payloadLoaded;
  if (!loadPayload(entry)) {
    return std::nullopt;
  }

  try {
    const fs::path exportDir = fs::path(runtime) / "pollen-desktop-clipboard";
    ensurePrivateDirectory(exportDir);
    const fs::path exportPath = exportDir / (entry.storageId + exportExtensionForEntry(entry));

    if (!writeTextFileAtomic(exportPath, binaryView(entry.data), FileUtils::privateFileMode())) {
      throw std::runtime_error("failed to write exported clipboard image");
    }
    m_exports.insert_or_assign(entry.storageId, exportPath.string());

    if (!wasLoaded) {
      evictPayload(entry);
    }
    return exportPath.string();
  } catch (const std::exception& e) {
    if (!wasLoaded) {
      evictPayload(entry);
    }
    kLog.warn("failed to export clipboard image: {}", e.what());
    return std::nullopt;
  }
}
