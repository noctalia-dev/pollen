#pragma once

#include "core/text_clipboard.h"
#include "shell/clipboard/clipboard_files.h"
#include "shell/clipboard/clipboard_history.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <poll.h>
#include <string>
#include <string_view>
#include <vector>

struct ext_data_control_device_v1;
struct ext_data_control_manager_v1;
struct ext_data_control_offer_v1;
struct ext_data_control_source_v1;
struct wl_seat;

class ClipboardService : public TextClipboard {
public:
  explicit ClipboardService(security::StorageKeyProvider& storageKeyProvider);
  ~ClipboardService() override;

  ClipboardService(const ClipboardService&) = delete;
  ClipboardService& operator=(const ClipboardService&) = delete;

  void bind(ext_data_control_manager_v1* manager, wl_seat* seat);
  void cleanup();

  bool isAvailable() const noexcept;
  ClipboardHistory& history() noexcept { return m_history; }
  std::size_t addPollFds(std::vector<pollfd>& fds) const;
  // The poll source has to advertise an immediate timeout while this is set:
  // adoption is only flushed from dispatchPollEvents, and a NULL selection
  // leaves the service with no fd to wake on.
  bool hasPendingOrphanAdopt() const noexcept;

  // TextClipboard implementation (used by UI controls for copy/paste). Reflects
  // the live selection, not history: a copy history declines to keep (password
  // hint, duplicate of a pin, blank or oversized text) is still what pastes.
  std::optional<std::string> clipboardText() override;
  std::shared_ptr<const ClipboardFiles> clipboardFiles() const { return m_selectionFiles; }
  void finishCut(const std::shared_ptr<const ClipboardFiles>& selection, std::vector<std::filesystem::path> remaining);
  bool copyFiles(const ClipboardFiles& files);
  // Both data-control and drag sources can outlive a send request. The poll loop owns the fd until drained.
  void sendFileList(int fd, const std::string& bytes);
  void setClipboardText(std::string text) override;

  // A Wayland selection is served by the client that owns it, so it disappears
  // when that client exits. When enabled, the shell claims the selection back
  // with the payload it already read, keeping the last copied item pasteable.
  // This is about the live selection, not the stored history, so it applies
  // regardless of history retention.
  void setKeepFromClosedApps(bool enabled);

  bool copyText(std::string text);
  bool copyText(std::string text, const std::string& mimeType);
  bool copyImagePng(std::vector<std::uint8_t> png);
  bool copyEntry(const ClipboardEntry& entry);
  // Drops unpinned history entries holding bytes with this fingerprint, and clears the selection when
  // Pollen Desktop still offers them. Returns true when anything was removed.
  bool forgetData(const ClipboardFingerprint& fingerprint);
  void dispatchPollEvents(const std::vector<pollfd>& fds, std::size_t startIdx, std::size_t count);

  // Called by the protocol listeners.
  void handleDataOffer(ext_data_control_offer_v1* offer);
  void handleOfferMimeType(ext_data_control_offer_v1* offer, const char* mimeType);
  void handleSelection(ext_data_control_offer_v1* offer);
  void destroyOffer(ext_data_control_offer_v1* offer);
  void handleSourceSend(ext_data_control_source_v1* source, const char* mimeType, int fd);
  void handleSourceCancelled(ext_data_control_source_v1* source);

private:
  struct OfferState {
    ext_data_control_offer_v1* offer = nullptr;
    std::vector<std::string> mimeTypes;
  };

  struct ActiveRead {
    int fd = -1;
    ext_data_control_offer_v1* offer = nullptr;
    std::string mimeType;
    std::vector<std::uint8_t> buffer;
    std::vector<std::string> offeredMimeTypes;
    // Set for selections advertising a password-manager hint: the text is kept
    // for paste only, never in history or the backup used for adoption.
    bool sensitive = false;
    bool kdeMove = false;
  };

  using Payload = std::shared_ptr<const std::vector<std::uint8_t>>;
  using Payloads = std::map<std::string, Payload, std::less<>>;
  struct OutgoingSource {
    ext_data_control_source_v1* source = nullptr;
    Payloads payloads;
  };

  // The payload of the current selection, kept so it can be re-offered when its
  // owner exits. Deliberately not subject to the history entry cap: an item too
  // large to store is still one the user expects to be able to paste.
  struct SelectionBackup {
    std::vector<std::string> mimeTypes;
    std::string dataMimeType;
    std::shared_ptr<const std::vector<std::uint8_t>> data;
  };

  struct ActiveWrite {
    int fd = -1;
    Payload data;
    std::size_t offset = 0;
  };

  const OfferState* findOffer(ext_data_control_offer_v1* offer) const;
  OfferState* findOffer(ext_data_control_offer_v1* offer);
  void clearOffers();
  void cancelActiveRead();
  void cancelActiveWrites();
  bool startReceive(ext_data_control_offer_v1* offer, std::string_view after = {}, bool kdeMove = false);
  void finishRead(bool discard);
  void setSelectionText(std::optional<std::string> text);
  void adoptOrphanedSelection();
  void flushPendingOrphanAdopt();
  bool copyData(std::vector<std::string> mimeTypes, std::vector<std::uint8_t> data);
  bool copyData(std::vector<std::string> mimeTypes, std::shared_ptr<const std::vector<std::uint8_t>> data);
  bool publish(Payloads payloads);
  bool queueOutgoingWrite(int fd, Payload data);
  void dispatchReadEvents(short revents);
  void dispatchWriteEvents(int fd, short revents);
  void drainOutgoingWrite(std::size_t index);
  void closeActiveWrite(std::size_t index);

  ext_data_control_manager_v1* m_manager = nullptr;
  wl_seat* m_seat = nullptr;
  ext_data_control_device_v1* m_device = nullptr;

  std::vector<OfferState> m_offers;
  ext_data_control_offer_v1* m_selectionOffer = nullptr;
  ActiveRead m_activeRead;
  std::vector<OutgoingSource> m_outgoingSources;
  std::vector<ActiveWrite> m_activeWrites;

  ClipboardHistory m_history;
  bool m_keepFromClosedApps = true;
  bool m_pendingOrphanAdopt = false;
  std::optional<SelectionBackup> m_selectionBackup;
  std::shared_ptr<const ClipboardFiles> m_selectionFiles;
  // Text of the live selection, or nullopt when it is empty or not text.
  std::mutex m_selectionMutex;
  std::optional<std::string> m_selectionText;
};
