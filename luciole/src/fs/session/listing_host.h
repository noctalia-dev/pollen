#pragma once

#include "fs/directory_session.h"

#include <cstddef>
#include <optional>
#include <string_view>

namespace luciole {
  // The published listing whose rows later passes fill in. It owns those passes and stops them before going away.
  // Main thread only.
  class ListingHost {
  public:
    virtual const DirectorySnapshot& listing() const = 0;
    virtual std::optional<std::size_t> findRow(std::string_view name) const = 0;
    // The icon a local entry's type gives it.
    virtual SharedFileIcon typeIcon(const DirectoryEntry& entry) = 0;
    // The same rows with more facts filled in. Observers may navigate or destroy the session: a pass that continues
    // afterwards first checks that it was not stopped.
    virtual void publishRows(DirectoryEntries entries) = 0;
    // As above; `pending` while more content types follow.
    virtual void publishContentTypes(DirectoryEntries entries, bool pending) = 0;
    // Rows must not change under an active drag or an open menu.
    virtual bool rowsFrozen() const = 0;
    // Rescans once the rows may change again; `invalidateFacts` also reads known facts of catalogue rows again.
    virtual void refreshWhenUnfrozen(bool invalidateFacts) = 0;

  protected:
    ~ListingHost() = default;
  };
} // namespace luciole
