#pragma once

#include "fs/cancel_token.h"
#include "fs/gio_interop.h"
#include "fs/location.h"
#include "fs/posix_fd.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace luciole {
  class HistoryMount;
  // The folders a job's items came from and went to, held so that history notices when another folder took a name.
  class ParentBindings {
  public:
    void bind(const Location& folder, const CancelToken& token);
    void releaseIf(const std::function<bool(const Location&)>& unneeded);
    void clear() { m_bindings.clear(); }
    ParentBindings duplicate() const;
    // Throws when a name no longer leads to its folder.
    void validate(const CancelToken& token) const;
    bool usesMount(const HistoryMount& mount) const;

  private:
    struct Binding {
      Location location;
      Fd native;
      GioPtr<GFile> lease;
      std::map<std::string, std::string> attributes;
    };
    std::vector<Binding> m_bindings;
  };
} // namespace luciole
