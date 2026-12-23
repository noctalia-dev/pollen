#pragma once

#include "scripting/api/callback_refs.h"

#include <chrono>
#include <cstdint>

namespace scripting {

  struct ApiModuleContext;

  // platform.idle: compositor idle notifications. The Wayland objects live on the main thread, so watching and
  // unwatching are queued. The callback ref doubles as the watch id returned to the script.
  class IdleApi {
  public:
    explicit IdleApi(ApiModuleContext& context) : m_context(context) {}
    ~IdleApi();

    IdleApi(const IdleApi&) = delete;
    IdleApi& operator=(const IdleApi&) = delete;

    void bindTo(lua_State* L);

    [[nodiscard]] bool watch(std::uint32_t timeoutMs, bool ignoreInhibitors, int callbackRef);
    [[nodiscard]] bool unwatch(int watchId);
    bool hasCallback(int callbackRef) const { return m_watches.contains(callbackRef); }
    bool callCallback(int callbackRef, bool idle, std::chrono::milliseconds budget);

  private:
    ApiModuleContext& m_context;
    CallbackRefs m_watches;
  };

} // namespace scripting
