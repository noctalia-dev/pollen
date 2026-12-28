#pragma once

#include "fs/gio_interop.h"
#include "fs/location.h"

namespace luciole {
  struct ProviderNode;
  namespace transfer {
    struct Work;
  }
  // Copies one provider item into a native folder: into a private stage on the same drive, verified, then renamed to
  // `target`. `parentInfo` and `existing` are the destination folder and the item to replace as last seen. `copiedMove`
  // is set when the job deletes the sources later. Throws with the reason when it fails.
  void downloadItem(
      ProviderNode& node, const Location& target, GFileInfo* parentInfo, GFileInfo* existing, bool copiedMove,
      transfer::Work& work
  );
} // namespace luciole
