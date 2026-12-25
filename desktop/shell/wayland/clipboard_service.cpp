#include "shell/wayland/clipboard_service.h"

#include "core/log.h"
#include "ext-data-control-v1-client-protocol.h"
#include "shell/clipboard/clipboard_mime.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <memory>
#include <poll.h>
#include <sodium.h>
#include <string_view>
#include <unistd.h>

namespace {

  // Ceiling on the live selection kept for adoption. Deliberately far above the
  // history limits, because an item too large to store is still one the user
  // expects to paste; it only exists to keep a pathological copy out of a
  // process that stays resident. Matches mutter's MAX_IMAGE_SIZE, which bounds
  // the equivalent cache in GNOME.
  constexpr std::size_t kMaxSelectionBackupBytes = 200U * 1024U * 1024U;

  constexpr Logger kLog("clipboard");

  void closeFd(int& fd) {
    if (fd >= 0) {
      close(fd);
      fd = -1;
    }
  }

  ClipboardService& self(void* data) { return *static_cast<ClipboardService*>(data); }

  const ext_data_control_device_v1_listener kDeviceListener = {
      .data_offer = [](void* data, ext_data_control_device_v1* /*device*/,
                       ext_data_control_offer_v1* offer) { self(data).handleDataOffer(offer); },
      .selection = [](void* data, ext_data_control_device_v1* /*device*/,
                      ext_data_control_offer_v1* offer) { self(data).handleSelection(offer); },
      .finished = [](void* data, ext_data_control_device_v1* /*device*/) { self(data).cleanup(); },
      .primary_selection = [](void* data, ext_data_control_device_v1* /*device*/,
                              ext_data_control_offer_v1* offer) { self(data).destroyOffer(offer); },
  };

  const ext_data_control_offer_v1_listener kOfferListener = {
      .offer = [](void* data, ext_data_control_offer_v1* offer, const char* mimeType) {
        self(data).handleOfferMimeType(offer, mimeType);
      },
  };

  const ext_data_control_source_v1_listener kSourceListener = {
      .send = [](void* data, ext_data_control_source_v1* source, const char* mimeType,
                 std::int32_t fd) { self(data).handleSourceSend(source, mimeType, fd); },
      .cancelled = [](void* data, ext_data_control_source_v1* source) { self(data).handleSourceCancelled(source); },
  };

} // namespace

ClipboardService::ClipboardService(security::StorageKeyProvider& storageKeyProvider) : m_history(storageKeyProvider) {}

void ClipboardService::setKeepFromClosedApps(bool enabled) {
  if (m_keepFromClosedApps == enabled) {
    return;
  }
  m_keepFromClosedApps = enabled;
  if (!enabled) {
    m_selectionBackup.reset();
    m_pendingOrphanAdopt = false;
  }
}

ClipboardService::~ClipboardService() { cleanup(); }

void ClipboardService::bind(ext_data_control_manager_v1* manager, wl_seat* seat) {
  if (m_manager == manager && m_seat == seat && m_device != nullptr) {
    return;
  }

  cleanup();

  m_manager = manager;
  m_seat = seat;
  m_device = ext_data_control_manager_v1_get_data_device(manager, seat);
  ext_data_control_device_v1_add_listener(m_device, &kDeviceListener, this);
  kLog.info("clipboard service bound via {}", ext_data_control_manager_v1_interface.name);
}

void ClipboardService::cleanup() {
  m_pendingOrphanAdopt = false;
  cancelActiveRead();
  cancelActiveWrites();
  clearOffers();

  for (auto& outgoing : m_outgoingSources) {
    ext_data_control_source_v1_destroy(outgoing.source);
  }
  m_outgoingSources.clear();

  if (m_device != nullptr) {
    ext_data_control_device_v1_destroy(m_device);
  }

  m_device = nullptr;
  m_selectionOffer = nullptr;
  m_selectionFiles.reset();
  setSelectionText(std::nullopt);
  m_seat = nullptr;
  m_manager = nullptr;
}

bool ClipboardService::isAvailable() const noexcept { return m_device != nullptr; }

std::size_t ClipboardService::addPollFds(std::vector<pollfd>& fds) const {
  const std::size_t start = fds.size();
  if (m_activeRead.fd >= 0) {
    fds.push_back({.fd = m_activeRead.fd, .events = POLLIN | POLLHUP | POLLERR, .revents = 0});
  }
  for (const auto& write : m_activeWrites) {
    if (write.fd >= 0) {
      fds.push_back({.fd = write.fd, .events = POLLOUT | POLLHUP | POLLERR, .revents = 0});
    }
  }
  return fds.size() - start;
}

bool ClipboardService::hasPendingOrphanAdopt() const noexcept { return m_pendingOrphanAdopt; }

std::optional<std::string> ClipboardService::clipboardText() {
  std::scoped_lock lock(m_selectionMutex);
  return m_selectionText;
}

void ClipboardService::finishCut(
    const std::shared_ptr<const ClipboardFiles>& selection, std::vector<std::filesystem::path> remaining
) {
  if (!selection || !selection->cut || m_selectionFiles != selection) {
    return;
  }
  if (!remaining.empty()) {
    m_selectionFiles = std::make_shared<ClipboardFiles>(ClipboardFiles{std::move(remaining), true});
    return;
  }
  m_selectionFiles.reset();
  m_selectionBackup.reset();
  if (m_device) {
    ext_data_control_device_v1_set_selection(m_device, nullptr);
  }
}

void ClipboardService::setSelectionText(std::optional<std::string> text) {
  std::scoped_lock lock(m_selectionMutex);
  if (m_selectionText.has_value()) {
    // May hold a password-hinted secret; do not leave it in freed memory.
    sodium_memzero(m_selectionText->data(), m_selectionText->size());
  }
  m_selectionText = std::move(text);
}

void ClipboardService::setClipboardText(std::string text) { (void)copyText(std::move(text)); }

bool ClipboardService::copyText(std::string text) {
  std::vector<std::uint8_t> data(text.begin(), text.end());
  return copyData({"text/plain;charset=utf-8", "text/plain"}, std::move(data));
}

bool ClipboardService::copyText(std::string text, const std::string& mimeType) {
  std::vector<std::uint8_t> data(text.begin(), text.end());
  return copyData(clipboard_mime::offeredFor(mimeType), std::move(data));
}

bool ClipboardService::copyFiles(const ClipboardFiles& files) {
  Payloads payloads;
  for (const auto* mime : {ClipboardFiles::uriList, ClipboardFiles::gnome, ClipboardFiles::kdeCut}) {
    auto encoded = files.encode(mime);
    if (!encoded) {
      return false;
    }
    payloads.emplace(mime, std::make_shared<const std::vector<std::uint8_t>>(encoded->begin(), encoded->end()));
  }
  return publish(std::move(payloads));
}

bool ClipboardService::copyImagePng(std::vector<std::uint8_t> png) {
  if (png.empty()) {
    return false;
  }
  return copyData({"image/png"}, std::move(png));
}

bool ClipboardService::copyEntry(const ClipboardEntry& entry) {
  if (entry.data.empty() || entry.dataMimeType.empty()) {
    return false;
  }

  return copyData(clipboard_mime::offeredFor(entry.dataMimeType), entry.data);
}

bool ClipboardService::forgetData(const ClipboardFingerprint& fingerprint) {
  bool removed = m_history.forget(fingerprint);

  if (m_selectionBackup.has_value() && fingerprint.matches(*m_selectionBackup->data)) {
    m_selectionBackup.reset();
    removed = true;
  }

  if (std::ranges::any_of(m_outgoingSources, [&fingerprint](const OutgoingSource& source) {
        // File offers stay out of history. Their KDE cut marker can match the text "0" or "1".
        if (source.payloads.contains(ClipboardFiles::gnome)) {
          return false;
        }
        return std::ranges::any_of(source.payloads, [&fingerprint](const auto& entry) {
          return fingerprint.matches(*entry.second);
        });
      })) {
    ext_data_control_device_v1_set_selection(m_device, nullptr);
    removed = true;
  }
  return removed;
}

bool ClipboardService::copyData(std::vector<std::string> mimeTypes, std::vector<std::uint8_t> data) {
  if (data.empty()) {
    return false;
  }
  return copyData(std::move(mimeTypes), std::make_shared<const std::vector<std::uint8_t>>(std::move(data)));
}

bool ClipboardService::copyData(
    std::vector<std::string> mimeTypes, std::shared_ptr<const std::vector<std::uint8_t>> data
) {
  if (mimeTypes.empty() || data == nullptr || data->empty()) {
    return false;
  }
  Payloads payloads;
  for (auto& mimeType : mimeTypes) {
    payloads.emplace(std::move(mimeType), data);
  }
  return publish(std::move(payloads));
}

bool ClipboardService::publish(Payloads payloads) {
  if (!m_device) {
    return false;
  }
  ext_data_control_source_v1* const source = ext_data_control_manager_v1_create_data_source(m_manager);
  ext_data_control_source_v1_add_listener(source, &kSourceListener, this);
  for (const auto& [mimeType, bytes] : payloads) {
    ext_data_control_source_v1_offer(source, mimeType.c_str());
  }
  m_outgoingSources.push_back({source, std::move(payloads)});
  ext_data_control_device_v1_set_selection(m_device, source);
  return true;
}

void ClipboardService::dispatchReadEvents(short revents) {
  if (m_activeRead.fd < 0) {
    return;
  }

  if ((revents & POLLERR) != 0) {
    finishRead(true);
    return;
  }

  std::array<std::uint8_t, 16384> buffer{};
  for (;;) {
    const ssize_t bytesRead = read(m_activeRead.fd, buffer.data(), buffer.size());
    if (bytesRead > 0) {
      const auto nextSize = m_activeRead.buffer.size() + static_cast<std::size_t>(bytesRead);
      // The read has to run to the ceiling of whatever might still want the
      // bytes: an item too large for history can still be worth keeping alive
      // for paste, so aborting at the history limit would silently cap
      // adoption too.
      const auto& mime = m_activeRead.mimeType;
      const std::size_t readLimit = mime == ClipboardFiles::kdeCut           ? 1
          : mime == ClipboardFiles::gnome || mime == ClipboardFiles::uriList ? ClipboardFiles::maxBytes
          : m_keepFromClosedApps                                             ? kMaxSelectionBackupBytes
                                                                             : clipboard_mime::maxEntryBytes(mime);
      if (nextSize > readLimit) {
        kLog.warn("discarding oversized clipboard selection ({} bytes)", nextSize);
        finishRead(true);
        return;
      }
      m_activeRead.buffer.insert(m_activeRead.buffer.end(), buffer.begin(), buffer.begin() + bytesRead);
      continue;
    }

    if (bytesRead == 0) {
      finishRead(false);
      return;
    }

    if (errno == EINTR) {
      continue;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      break;
    }

    finishRead(true);
    return;
  }

  if ((revents & POLLHUP) != 0) {
    finishRead(false);
  }
}

void ClipboardService::dispatchPollEvents(const std::vector<pollfd>& fds, std::size_t startIdx, std::size_t count) {
  const std::size_t end = std::min(fds.size(), startIdx + count);
  for (std::size_t i = startIdx; i < end; ++i) {
    if (fds[i].revents == 0) {
      continue;
    }
    if (fds[i].fd == m_activeRead.fd) {
      dispatchReadEvents(fds[i].revents);
    }
  }

  for (std::size_t i = startIdx; i < end; ++i) {
    if (fds[i].revents == 0) {
      continue;
    }
    dispatchWriteEvents(fds[i].fd, fds[i].revents);
  }

  flushPendingOrphanAdopt();
}

void ClipboardService::handleDataOffer(ext_data_control_offer_v1* offer) {
  m_offers.push_back({.offer = offer, .mimeTypes = {}});
  ext_data_control_offer_v1_add_listener(offer, &kOfferListener, this);
}

void ClipboardService::handleOfferMimeType(ext_data_control_offer_v1* offer, const char* mimeType) {
  auto* state = findOffer(offer);
  if (state == nullptr || mimeType == nullptr) {
    return;
  }
  state->mimeTypes.emplace_back(mimeType);
}

void ClipboardService::handleSelection(ext_data_control_offer_v1* offer) {
  cancelActiveRead();
  destroyOffer(m_selectionOffer);
  m_selectionOffer = offer;
  m_selectionFiles.reset();
  setSelectionText(std::nullopt);

  if (offer == nullptr) {
    // A null selection is normal during handoff between clients. Defer adoption
    // until the next poll tick so a replacement offer in the same dispatch batch
    // can arrive first; only adopt if the selection is still empty then.
    m_pendingOrphanAdopt = true;
    return;
  }

  m_pendingOrphanAdopt = false;
  m_selectionBackup.reset();
  if (!startReceive(offer)) {
    kLog.debug("selection offer has no supported MIME types");
  }
}

void ClipboardService::flushPendingOrphanAdopt() {
  if (!m_pendingOrphanAdopt) {
    return;
  }
  // Cleared before the selection check so the pending state always lasts a
  // single tick; the poll source keys its immediate timeout on it.
  m_pendingOrphanAdopt = false;
  if (m_selectionOffer != nullptr) {
    return;
  }
  adoptOrphanedSelection();
}

void ClipboardService::adoptOrphanedSelection() {
  if (!m_keepFromClosedApps || !m_selectionBackup.has_value()) {
    return;
  }

  const SelectionBackup backup = std::move(*m_selectionBackup);
  m_selectionBackup.reset();

  if (backup.data == nullptr || backup.data->empty()) {
    return;
  }

  if (!clipboard_mime::looksComplete(backup.dataMimeType, *backup.data)) {
    kLog.warn("not adopting orphaned selection: {} payload is truncated", backup.dataMimeType);
    return;
  }

  if (copyData(backup.mimeTypes, backup.data)) {
    kLog.debug("adopted orphaned selection: {} ({} bytes)", backup.dataMimeType, backup.data->size());
  }
}

void ClipboardService::handleSourceSend(ext_data_control_source_v1* source, const char* mimeType, int fd) {
  const auto it = std::ranges::find(m_outgoingSources, source, &OutgoingSource::source);
  if (it != m_outgoingSources.end() && mimeType != nullptr) {
    const auto mimeIt = it->payloads.find(mimeType);
    if (mimeIt != it->payloads.end() && queueOutgoingWrite(fd, mimeIt->second)) {
      return;
    }
  }
  if (fd >= 0) {
    close(fd);
  }
}

void ClipboardService::handleSourceCancelled(ext_data_control_source_v1* source) {
  const auto it = std::ranges::find(m_outgoingSources, source, &OutgoingSource::source);
  if (it == m_outgoingSources.end()) {
    return;
  }

  ext_data_control_source_v1_destroy(it->source);
  m_outgoingSources.erase(it);
}

const ClipboardService::OfferState* ClipboardService::findOffer(ext_data_control_offer_v1* offer) const {
  const auto it = std::ranges::find(m_offers, offer, &OfferState::offer);
  return it != m_offers.end() ? &*it : nullptr;
}

ClipboardService::OfferState* ClipboardService::findOffer(ext_data_control_offer_v1* offer) {
  const auto it = std::ranges::find(m_offers, offer, &OfferState::offer);
  return it != m_offers.end() ? &*it : nullptr;
}

void ClipboardService::destroyOffer(ext_data_control_offer_v1* offer) {
  const auto it = std::ranges::find(m_offers, offer, &OfferState::offer);
  if (it == m_offers.end()) {
    return;
  }

  ext_data_control_offer_v1_destroy(offer);
  m_offers.erase(it);
}

void ClipboardService::clearOffers() {
  for (const auto& offer : m_offers) {
    ext_data_control_offer_v1_destroy(offer.offer);
  }
  m_offers.clear();
}

void ClipboardService::cancelActiveRead() {
  closeFd(m_activeRead.fd);
  if (m_activeRead.sensitive) {
    sodium_memzero(m_activeRead.buffer.data(), m_activeRead.buffer.size());
  }
  m_activeRead.buffer.clear();
  m_activeRead.mimeType.clear();
  m_activeRead.offeredMimeTypes.clear();
  m_activeRead.offer = nullptr;
  m_activeRead.sensitive = false;
}

void ClipboardService::cancelActiveWrites() {
  for (auto& write : m_activeWrites) {
    closeFd(write.fd);
  }
  m_activeWrites.clear();
}

bool ClipboardService::startReceive(ext_data_control_offer_v1* offer, std::string_view after, bool kdeMove) {
  const OfferState* state = findOffer(offer);
  if (state == nullptr) {
    return false;
  }

  // A password-hinted selection is still read so it can be pasted into shell
  // text fields; finishRead keeps it out of history and adoption. Only its text
  // flavour is useful for that.
  const bool sensitive = clipboard_mime::advertisesPasswordHint(state->mimeTypes);
  // Keep the text/image flavour for history. File operations use only the live file offer, never plain text.
  std::string mimeType;
  if (after.empty()) {
    mimeType = clipboard_mime::preferred(state->mimeTypes);
  }
  if (mimeType.empty() && !sensitive) {
    mimeType = after == ClipboardFiles::kdeCut ? ClipboardFiles::uriList : ClipboardFiles::preferred(state->mimeTypes);
  }
  if (mimeType.empty() || (sensitive && !clipboard_mime::isText(mimeType))) {
    return false;
  }

  int pipeFds[2] = {-1, -1};
  if (pipe2(pipeFds, O_CLOEXEC | O_NONBLOCK) != 0) {
    return false;
  }

  ext_data_control_offer_v1_receive(offer, mimeType.c_str(), pipeFds[1]);
  close(pipeFds[1]);

  m_activeRead.fd = pipeFds[0];
  m_activeRead.offer = offer;
  m_activeRead.mimeType = mimeType;
  m_activeRead.buffer.clear();
  m_activeRead.offeredMimeTypes = state->mimeTypes;
  m_activeRead.sensitive = sensitive;
  m_activeRead.kdeMove = kdeMove;
  return true;
}

void ClipboardService::finishRead(bool discard) {
  const bool shouldStore = !discard && !m_activeRead.buffer.empty();
  const bool sensitive = m_activeRead.sensitive;
  const std::string mimeType = m_activeRead.mimeType;
  auto mimeTypes = std::move(m_activeRead.offeredMimeTypes);
  auto data = std::move(m_activeRead.buffer);
  auto* offer = m_activeRead.offer;
  const bool kdeMove = m_activeRead.kdeMove;

  cancelActiveRead();

  if (offer == m_selectionOffer) {
    const bool files = mimeType == ClipboardFiles::gnome || mimeType == ClipboardFiles::uriList;
    const bool marker = mimeType == ClipboardFiles::kdeCut;
    bool more = false;
    if (files) {
      if (shouldStore) {
        const std::string_view bytes(reinterpret_cast<const char*>(data.data()), data.size());
        if (auto parsed = ClipboardFiles::parse(mimeType, bytes, kdeMove)) {
          m_selectionFiles = std::make_shared<ClipboardFiles>(std::move(*parsed));
        }
      }
    } else if (marker) {
      if (shouldStore && data.size() == 1 && (data.front() == '0' || data.front() == '1')) {
        more = startReceive(offer, mimeType, data.front() == '1');
      }
    } else if (!sensitive) {
      more = startReceive(offer, mimeType);
    }
    if (!more) {
      destroyOffer(m_selectionOffer);
      m_selectionOffer = nullptr;
    }
    if (files || marker) {
      return;
    }
  }

  if (!shouldStore) {
    if (sensitive) {
      sodium_memzero(data.data(), data.size());
    }
    return;
  }

  // Paste follows the live selection whatever history makes of it below.
  if (clipboard_mime::isText(mimeType)) {
    setSelectionText(std::string(data.begin(), data.end()));
  }

  if (sensitive) {
    kLog.debug("keeping clipboard selection out of history: password-hint MIME advertised");
    sodium_memzero(data.data(), data.size());
    return;
  }

  if (!std::ranges::contains(mimeTypes, mimeType)) {
    mimeTypes.push_back(mimeType);
  }

  if (!m_keepFromClosedApps) {
    m_history.add(mimeType, std::move(mimeTypes), std::move(data));
    return;
  }

  // The backup takes the buffer, which can be large; the history copy is
  // bounded by the per-kind entry limit.
  auto payload = std::make_shared<const std::vector<std::uint8_t>>(std::move(data));
  // The compositor sends our own copies back to us; share those bytes instead of holding a large image twice.
  for (const auto& source : m_outgoingSources) {
    const auto own = source.payloads.find(mimeType);
    if (own != source.payloads.end() && *own->second == *payload) {
      payload = own->second;
      break;
    }
  }
  m_selectionBackup = SelectionBackup{
      .mimeTypes = clipboard_mime::offeredFor(mimeType),
      .dataMimeType = mimeType,
      .data = payload,
  };
  if (payload->size() <= clipboard_mime::maxEntryBytes(mimeType)) {
    m_history.add(mimeType, std::move(mimeTypes), *payload);
  }
}

void ClipboardService::sendFileList(int fd, const std::string& bytes) {
  if (!queueOutgoingWrite(fd, std::make_shared<const std::vector<std::uint8_t>>(bytes.begin(), bytes.end()))) {
    closeFd(fd);
  }
}

bool ClipboardService::queueOutgoingWrite(int fd, Payload data) {
  if (fd < 0 || data == nullptr || data->empty()) {
    return false;
  }

  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) != 0) {
    kLog.warn("failed to make clipboard send fd nonblocking");
    return false;
  }

  m_activeWrites.push_back(
      ActiveWrite{
          .fd = fd,
          .data = std::move(data),
          .offset = 0,
      }
  );
  drainOutgoingWrite(m_activeWrites.size() - 1);
  return true;
}

void ClipboardService::dispatchWriteEvents(int fd, short revents) {
  if (fd < 0 || revents == 0) {
    return;
  }

  const auto findWrite = [this, fd] { return std::ranges::find(m_activeWrites, fd, &ActiveWrite::fd); };

  auto it = findWrite();
  if (it == m_activeWrites.end()) {
    return;
  }

  if ((revents & POLLOUT) != 0) {
    drainOutgoingWrite(static_cast<std::size_t>(it - m_activeWrites.begin()));
    it = findWrite();
  }

  if (it != m_activeWrites.end() && (revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
    closeActiveWrite(static_cast<std::size_t>(it - m_activeWrites.begin()));
  }
}

void ClipboardService::drainOutgoingWrite(std::size_t index) {
  if (index >= m_activeWrites.size()) {
    return;
  }

  auto& writeState = m_activeWrites[index];
  if (writeState.fd < 0 || writeState.data == nullptr) {
    closeActiveWrite(index);
    return;
  }

  const auto& data = *writeState.data;
  while (writeState.offset < data.size()) {
    const auto* bytes = reinterpret_cast<const char*>(data.data() + writeState.offset);
    const std::size_t remaining = data.size() - writeState.offset;
    const ssize_t written = write(writeState.fd, bytes, remaining);
    if (written > 0) {
      writeState.offset += static_cast<std::size_t>(written);
      continue;
    }
    if (written < 0 && errno == EINTR) {
      continue;
    }
    if (written < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      return;
    }
    closeActiveWrite(index);
    return;
  }

  closeActiveWrite(index);
}

void ClipboardService::closeActiveWrite(std::size_t index) {
  if (index >= m_activeWrites.size()) {
    return;
  }
  closeFd(m_activeWrites[index].fd);
  if (index + 1 < m_activeWrites.size()) {
    m_activeWrites[index] = std::move(m_activeWrites.back());
  }
  m_activeWrites.pop_back();
}
