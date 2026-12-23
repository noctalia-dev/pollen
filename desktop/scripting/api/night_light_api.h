#pragma once

#include "scripting/api/callback_refs.h"

#include <chrono>

namespace scripting {

  struct ApiModuleContext;
  struct ScriptNightLightState;

  // platform.nightlight: actions and watches are queued. The callback ref doubles as the watch id returned to the
  // script.
  class NightLightApi {
  public:
    explicit NightLightApi(ApiModuleContext& context) : m_context(context) {}
    ~NightLightApi();

    NightLightApi(const NightLightApi&) = delete;
    NightLightApi& operator=(const NightLightApi&) = delete;

    void bindTo(lua_State* L);

    [[nodiscard]] bool watch(int callbackRef);
    [[nodiscard]] bool unwatch(int watchId);
    bool hasCallback(int callbackRef) const { return m_watches.contains(callbackRef); }
    bool callCallback(int callbackRef, const ScriptNightLightState& state, std::chrono::milliseconds budget);

  private:
    ApiModuleContext& m_context;
    CallbackRefs m_watches;
  };

} // namespace scripting
