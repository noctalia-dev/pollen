#include "scripting/api/compositor_api.h"

#include "core/deferred_call.h"
#include "core/log.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"
#include "scripting/script_io_pool.h"
#include "umbriel/umbriel_runtime.h"

#include <nlohmann/json.hpp>

namespace scripting {

  namespace {
    constexpr Logger kLog("luau");
    constexpr std::size_t kMaxPendingUmbrielActionsPerHost = 16;
    constexpr std::size_t kMaxCompositorSubscriptionsPerHost = 4;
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
      request["cmd"] = "action";

      auto& api = boundOwner<CompositorApi>(L);
      std::string socketPath = compositors::umbriel::findSocketPath();
      if (socketPath.empty()) {
        lua_pushboolean(L, 0);
        return 1;
      }

      std::string payload = request.dump();
      payload.push_back('\n');
      const int callbackRef = lua_isfunction(L, 2) ? lua_ref(L, 2) : LUA_NOREF;
      const bool ok = api.startAction(std::move(socketPath), std::move(payload), callbackRef);
      if (!ok && callbackRef != LUA_NOREF) {
        lua_unref(L, callbackRef);
      }
      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    // platform.compositor.name() -> string: always "umbriel".
    int luau_compositor_name(lua_State* L) {
      lua_pushliteral(L, "umbriel");
      return 1;
    }

    // Umbriel streams only the families it is asked for, so options.events must be a non-empty array of names.
    std::vector<std::string> compositorSubscribeEventsFromLua(lua_State* L) {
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
          luaL_error(L, "platform.compositor.subscribe: options.events[%d] must be a string", i);
        }
        size_t len = 0;
        const char* value = lua_tolstring(L, -1, &len);
        events.emplace_back(value, len);
        lua_pop(L, 1);
      }
      lua_pop(L, 1);
      return events;
    }

    // platform.compositor.subscribe(options, callback) -> id. `callback(event, data)` receives every message on an
    // Umbriel event-stream connection the shell opens for this subscription, ("error", message) when Umbriel rejects
    // it, and ("reset", nil) whenever the connection drops before it reconnects.
    int luau_compositor_subscribe(lua_State* L) {
      if (!lua_isnoneornil(L, 1)) {
        luaL_checktype(L, 1, LUA_TTABLE);
      }
      luaL_checktype(L, 2, LUA_TFUNCTION);
      std::vector<std::string> events = compositorSubscribeEventsFromLua(L);
      auto& api = boundOwner<CompositorApi>(L);
      const int callbackRef = lua_ref(L, 2);
      if (!api.subscribe(std::move(events), callbackRef)) {
        lua_unref(L, callbackRef);
        luaL_error(
            L, "platform.compositor.subscribe: at most %d subscriptions per entry",
            static_cast<int>(kMaxCompositorSubscriptionsPerHost)
        );
      }
      lua_pushinteger(L, callbackRef);
      return 1;
    }

    // platform.compositor.unsubscribe(id) -> bool (false when the id is not an active subscription)
    int luau_compositor_unsubscribe(lua_State* L) {
      const int subscriptionId = luaL_checkinteger(L, 1);
      lua_pushboolean(L, boundOwner<CompositorApi>(L).unsubscribe(subscriptionId) ? 1 : 0);
      return 1;
    }

    constexpr luaL_Reg kUmbrielFunctions[] = {{"action", luau_umbriel_action}};
    constexpr luaL_Reg kCompositorFunctions[] = {
        {"name", luau_compositor_name},
        {"subscribe", luau_compositor_subscribe},
        {"unsubscribe", luau_compositor_unsubscribe},
    };
  } // namespace

  CompositorApi::~CompositorApi() {
    if (auto release = m_context.shell.releaseCompositorSubscriptionsHook()) {
      DeferredCall::callLater([release = std::move(release), hostId = m_context.hostId] { release(hostId); });
    }
  }

  void CompositorApi::bindTo(lua_State* L) {
    bindTable(L, "umbriel", kUmbrielFunctions, *this);
    bindTable(L, "compositor", kCompositorFunctions, *this);
  }

  bool CompositorApi::startAction(std::string socketPath, std::string payload, int callbackRef) {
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
                                                       socketPath = std::move(socketPath), payload = std::move(payload),
                                                       handler = std::move(handler)] {
      std::optional<std::string> error;
      const auto reply = compositors::umbriel::exchange(socketPath, payload, kUmbrielActionTimeout);
      using Status = compositors::umbriel::IpcReply::Status;
      switch (reply.status) {
      case Status::Replied:
        if (!reply.json->is_object()) {
          error = "invalid reply from umbriel";
        } else if (const auto err = reply.json->find("err"); err != reply.json->end()) {
          error = err->is_string() ? err->get<std::string>() : err->dump();
        } else if (!reply.json->contains("ok")) {
          error = "invalid reply from umbriel";
        }
        break;
      case Status::Unavailable:
        error = "cannot connect to umbriel";
        break;
      case Status::WriteFailed:
      case Status::ReadFailed:
      case Status::NoResponse:
        error = "no reply from umbriel";
        break;
      case Status::InvalidJson:
        error = "invalid reply from umbriel";
        break;
      }
      if (error.has_value()) {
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

  bool CompositorApi::callActionCallback(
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

  bool CompositorApi::subscribe(std::vector<std::string> events, int callbackRef) {
    if (m_subscriptions.size() >= kMaxCompositorSubscriptionsPerHost) {
      return false;
    }
    m_subscriptions.add(callbackRef);
    m_context.queue({
        .kind = ScriptSideEffectKind::CompositorSubscribe,
        .hostId = m_context.hostId,
        .callbackRef = callbackRef,
        .compositorEvents = std::move(events),
    });
    return true;
  }

  bool CompositorApi::unsubscribe(int subscriptionId) {
    if (!m_subscriptions.release(m_context.thread, subscriptionId)) {
      return false;
    }
    m_context.queue(
        {.kind = ScriptSideEffectKind::CompositorUnsubscribe, .hostId = m_context.hostId, .callbackRef = subscriptionId}
    );
    return true;
  }

  bool CompositorApi::callEventCallback(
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
    return m_context.calls.call(L, "compositor event callback", 2, budget);
  }

} // namespace scripting
