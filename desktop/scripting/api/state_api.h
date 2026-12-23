#pragma once

#include "scripting/api/callback_refs.h"

#include <chrono>
#include <functional>
#include <string>

namespace scripting {

  struct ApiModuleContext;

  // Data all entries of one plugin share, stored outside their VMs. Values cross as JSON.
  class StateApi {
  public:
    // Registers a watch with the shared store. The runtime owns the token and the delivery.
    using WatchHandler = std::function<void(std::string key, int callbackRef)>;

    explicit StateApi(ApiModuleContext& context) : m_context(context) {}

    void bindTo(lua_State* L);
    void setWatchHandler(WatchHandler handler) { m_watchHandler = std::move(handler); }

    void watch(std::string key, int callbackRef);
    bool hasWatchCallback(int callbackRef) const { return m_watches.contains(callbackRef); }
    bool callWatchCallback(int callbackRef, const std::string& json, std::chrono::milliseconds budget);

  private:
    ApiModuleContext& m_context;
    CallbackRefs m_watches;
    WatchHandler m_watchHandler;
  };

} // namespace scripting
