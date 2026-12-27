#pragma once

#include "fs/cancel_token.h"
#include "fs/gio_interop.h"
#include "fs/location.h"
#include "fs/transfer_types.h"

#include <atomic>
#include <cstdint>

namespace luciole {
  struct ProviderNode;
  namespace transfer {
    struct Work;
  }
  // MTP can upload a native file under its final name even when the device cannot rename or copy objects.
  // Prepare same-device sources and replacements locally before mutating the destination.
  // `parent` and `existing` are the destination folder and the item to replace as last seen. Throws with the reason,
  // and with the place of anything left behind, when it fails.
  void uploadToDevice(
      ProviderNode& node, const Location& target, GFileInfo* parent, GFileInfo* existing, TransferAction action,
      const CancelToken& token, std::atomic<std::uint64_t>& bytes, const transfer::Work* observers
  );
} // namespace luciole
