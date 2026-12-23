#pragma once

#include "lua.h"

#include <cstddef>
#include <unordered_set>

namespace scripting {

  // Registry refs of the plugin functions one module still has to call. Closing the VM frees whatever is left.
  class CallbackRefs {
  public:
    std::size_t size() const noexcept { return m_refs.size(); }
    bool contains(int ref) const { return m_refs.contains(ref); }
    void add(int ref) { m_refs.insert(ref); }
    void forget(int ref) { m_refs.erase(ref); }

    // Pushes a pending callback and releases it, for a result that arrives once.
    void take(lua_State* L, int ref) {
      lua_getref(L, ref);
      release(L, ref);
    }
    bool release(lua_State* L, int ref) {
      if (m_refs.erase(ref) == 0) {
        return false;
      }
      lua_unref(L, ref);
      return true;
    }

  private:
    std::unordered_set<int> m_refs;
  };

} // namespace scripting
