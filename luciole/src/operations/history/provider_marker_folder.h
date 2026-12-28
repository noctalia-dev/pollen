#pragma once

#include "fs/cancel_token.h"
#include "fs/gio_interop.h"
#include "fs/location.h"

#include <string>

namespace luciole {
  // A private folder that provider history creates under a random name and recognizes again by a random token
  // written inside. Deletes nothing by itself: its owner first checks what the folder still holds.
  class ProviderMarkerFolder {
  public:
    static constexpr const char* kMarker = "history-token";
    explicit ProviderMarkerFolder(const Location& parent);
    const Location& location() const { return m_location; }
    void create(const CancelToken& token);
    // An attempt without a confirmed creation can still have created the folder.
    bool attempted() const { return m_attempted; }
    bool created() const { return m_created; }
    bool marked() const { return m_marked; }
    // Throws unless the folder is still private and holds the token.
    void verifyMarker(const CancelToken& token) const;

  private:
    Location m_location;
    // Keep GVfs mount specs alive until this record's worker I/O and cleanup have finished.
    // Location is URI-only; temporary query handles alone can lose GVfs's weakly interned spec.
    GioPtr<GFile> m_handle;
    std::string m_token;
    bool m_attempted = false, m_created = false, m_marked = false;
  };
} // namespace luciole
