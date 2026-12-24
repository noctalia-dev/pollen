#include "scripting/api/umbriel_api.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"
#include "scripting/script_io_pool.h"
#include "umbriel-ipc/client.h"

#include <nlohmann/json.hpp>

namespace scripting {

  namespace {
    constexpr Logger kLog("luau");
    constexpr std::size_t kMaxPendingUmbrielActionsPerHost = 16;
    constexpr std::size_t kMaxUmbrielSubscriptionsPerHost = 4;
    // Matches the reply timeout of `umbriel msg`.
    constexpr auto kUmbrielActionTimeout = std::chrono::seconds(2);

    // platform.umbriel.action(request, callback?) -> bool. `request` is the typed action request from Umbriel's IPC
    // reference without `cmd`, for example { action = "workspace-set-layout", layout = "dwindle" }.
    int luau_umbriel_action(lua_State* L) {
      luaL_checktype(L, 1, LUA_TTABLE);
      if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TFUNCTION);
      }

      nlohmann::json request = luaToJson(L, 1);
      if (!request.is_object()) {
        luaL_argerror(L, 1, "expected an action request table");
      }
      const auto action = request.find("action");
      if (action == request.end() || !action->is_string() || action->get_ref<const std::string&>().empty()) {
        luaL_argerror(L, 1, "expected a non-empty `action` string");
      }
      if (request.contains("cmd")) {
        luaL_argerror(L, 1, "`cmd` is set by the host");
      }

      auto& api = boundOwner<UmbrielApi>(L);
      std::string socketPath = pollen::umbriel::ipc::socketPath();
      if (socketPath.empty()) {
        lua_pushboolean(L, 0);
        return 1;
      }

      const int callbackRef = lua_isfunction(L, 2) ? lua_ref(L, 2) : LUA_NOREF;
      const bool ok = api.startAction(std::move(socketPath), std::move(request), callbackRef);
      if (!ok && callbackRef != LUA_NOREF) {
        lua_unref(L, callbackRef);
      }
      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    // Umbriel streams only the families it is asked for, so options.events must be a non-empty array of names.
    std::vector<std::string> umbrielSubscribeEventsFromLua(lua_State* L) {
      if (lua_isnoneornil(L, 1)) {
        luaL_argerror(L, 1, "options.events is required on Umbriel");
      }
      lua_getfield(L, 1, "events");
      if (!lua_istable(L, -1) || lua_objlen(L, -1) == 0) {
        luaL_argerror(L, 1, "options.events must be a non-empty array of event names");
      }
      const int eventsIdx = lua_gettop(L);
      const int count = lua_objlen(L, eventsIdx);
      std::vector<std::string> events;
      events.reserve(static_cast<std::size_t>(count));
      for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, eventsIdx, i);
        if (lua_type(L, -1) != LUA_TSTRING) {
          luaL_error(L, "platform.umbriel.subscribe: options.events[%d] must be a string", i);
        }
        size_t len = 0;
        const char* value = lua_tolstring(L, -1, &len);
        events.emplace_back(value, len);
        lua_pop(L, 1);
      }
      lua_pop(L, 1);
      return events;
    }

    // platform.umbriel.subscribe(options, callback) -> id. `callback(event, data)` receives every message on an
    // Umbriel event-stream connection the shell opens for this subscription, ("error", message) when Umbriel rejects
    // it, and ("reset", nil) whenever the connection drops before it reconnects.
    int luau_umbriel_subscribe(lua_State* L) {
      if (!lua_isnoneornil(L, 1)) {
        luaL_checktype(L, 1, LUA_TTABLE);
      }
      luaL_checktype(L, 2, LUA_TFUNCTION);
      std::vector<std::string> events = umbrielSubscribeEventsFromLua(L);
      auto& api = boundOwner<UmbrielApi>(L);
      const int callbackRef = lua_ref(L, 2);
      if (!api.subscribe(std::move(events), callbackRef)) {
        lua_unref(L, callbackRef);
        luaL_error(
            L, "platform.umbriel.subscribe: at most %d subscriptions per entry",
            static_cast<int>(kMaxUmbrielSubscriptionsPerHost)
        );
      }
      lua_pushinteger(L, callbackRef);
      return 1;
    }

    // platform.umbriel.unsubscribe(id) -> bool (false when the id is not an active subscription)
    int luau_umbriel_unsubscribe(lua_State* L) {
      const int subscriptionId = luaL_checkinteger(L, 1);
      lua_pushboolean(L, boundOwner<UmbrielApi>(L).unsubscribe(subscriptionId) ? 1 : 0);
      return 1;
    }

    constexpr luaL_Reg kUmbrielFunctions[] = {
        {"action", luau_umbriel_action},
        {"subscribe", luau_umbriel_subscribe},
        {"unsubscribe", luau_umbriel_unsubscribe},
    };
  } // namespace

  UmbrielApi::~UmbrielApi() {
    if (auto release = m_context.shell.releaseUmbrielSubscriptionsHook()) {
      DeferredCall::callLater([release = std::move(release), hostId = m_context.hostId] { release(hostId); });
    }
  }

  void UmbrielApi::bindTo(lua_State* L) { bindTable(L, "umbriel", kUmbrielFunctions, *this); }

  bool UmbrielApi::startAction(std::string socketPath, nlohmann::json request, int callbackRef) {
    const bool wantsReply = callbackRef > LUA_REFNIL;
    if (wantsReply && m_actions.size() >= kMaxPendingUmbrielActionsPerHost) {
      return false;
    }
    auto handler = m_actionResultHandler;
    if (wantsReply && !handler) {
      return false;
    }

    if (wantsReply) {
      m_actions.add(callbackRef);
    }
    const bool queued = ScriptIoPool::instance().post([hostId = m_context.hostId, callbackRef, wantsReply,
                                                       socketPath = std::move(socketPath), request = std::move(request),
                                                       handler = std::move(handler)]() mutable {
      auto reply = pollen::umbriel::ipc::action(
          socketPath, std::move(request), std::chrono::steady_clock::now() + kUmbrielActionTimeout
      );
      std::optional<std::string> error;
      if (!reply) {
        error = std::move(reply.error());
        kLog.debug("umbriel action failed: {}", *error);
      }
      if (wantsReply) {
        handler(hostId, callbackRef, std::move(error));
      }
    });
    if (!queued && wantsReply) {
      m_actions.forget(callbackRef);
    }
    return queued;
  }

  bool UmbrielApi::callActionCallback(
      int callbackRef, const std::optional<std::string>& error, std::chrono::milliseconds budget
  ) {
    lua_State* L = m_context.thread;
    m_actions.take(L, callbackRef);
    lua_pushboolean(L, error.has_value() ? 0 : 1);
    if (error.has_value()) {
      pushString(L, *error);
    } else {
      lua_pushnil(L);
    }
    return m_context.calls.call(L, "umbriel action callback", 2, budget);
  }

  bool UmbrielApi::subscribe(std::vector<std::string> events, int callbackRef) {
    if (m_subscriptions.size() >= kMaxUmbrielSubscriptionsPerHost) {
      return false;
    }
    m_subscriptions.add(callbackRef);
    m_context.queue({
        .kind = ScriptSideEffectKind::UmbrielSubscribe,
        .hostId = m_context.hostId,
        .callbackRef = callbackRef,
        .umbrielEvents = std::move(events),
    });
    return true;
  }

  bool UmbrielApi::unsubscribe(int subscriptionId) {
    if (!m_subscriptions.release(m_context.thread, subscriptionId)) {
      return false;
    }
    m_context.queue(
        {.kind = ScriptSideEffectKind::UmbrielUnsubscribe, .hostId = m_context.hostId, .callbackRef = subscriptionId}
    );
    return true;
  }

  bool UmbrielApi::callEventCallback(
      int callbackRef, const std::string& event, const nlohmann::json* data, std::chrono::milliseconds budget
  ) {
    // Subscription callbacks fire repeatedly; the ref lives until unsubscribe() or the VM closes.
    lua_State* L = m_context.thread;
    lua_getref(L, callbackRef);
    pushString(L, event);
    if (data == nullptr) {
      lua_pushnil(L);
    } else {
      jsonToLua(L, *data);
    }
    return m_context.calls.call(L, "umbriel event callback", 2, budget);
  }

} // namespace scripting
