#pragma once

#include "scripting/api/callback_refs.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <vector>

namespace scripting {

  struct ApiModuleContext;

  // platform.compositor and platform.umbriel: the compositor's event stream and its typed actions. Subscriptions run
  // over a connection the shell opens for each, so they are queued; the callback ref doubles as the subscription id.
  class CompositorApi {
  public:
    // Runs on an IO thread. `error` is nullopt when Umbriel accepted the action.
    using ActionResultHandler =
        std::function<void(std::uint64_t hostId, int callbackRef, std::optional<std::string> error)>;

    explicit CompositorApi(ApiModuleContext& context) : m_context(context) {}
    ~CompositorApi();

    CompositorApi(const CompositorApi&) = delete;
    CompositorApi& operator=(const CompositorApi&) = delete;

    void bindTo(lua_State* L);
    void setActionResultHandler(ActionResultHandler handler) { m_actionResultHandler = std::move(handler); }

    // Sends one typed action request to the Umbriel socket on the script IO pool. `callbackRef` may be
    // LUA_NOREF for fire-and-forget; otherwise the reply arrives as cb(ok, err).
    [[nodiscard]] bool startAction(std::string socketPath, std::string payload, int callbackRef);
    bool hasActionCallback(int callbackRef) const { return m_actions.contains(callbackRef); }
    bool callActionCallback(int callbackRef, const std::optional<std::string>& error, std::chrono::milliseconds budget);

    [[nodiscard]] bool subscribe(std::vector<std::string> events, int callbackRef);
    [[nodiscard]] bool unsubscribe(int subscriptionId);
    bool hasEventCallback(int callbackRef) const { return m_subscriptions.contains(callbackRef); }
    // `data` is null for the "reset" event.
    bool callEventCallback(
        int callbackRef, const std::string& event, const nlohmann::json* data, std::chrono::milliseconds budget
    );

  private:
    ApiModuleContext& m_context;
    CallbackRefs m_actions;
    CallbackRefs m_subscriptions;
    ActionResultHandler m_actionResultHandler;
  };

} // namespace scripting
