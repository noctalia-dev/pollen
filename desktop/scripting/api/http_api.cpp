#include "scripting/api/http_api.h"

#include "core/deferred_call.h"
#include "net/http_client.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"
#include "system/process/line_buffer.h"

#include <filesystem>

namespace scripting {

  namespace {
    constexpr std::size_t kMaxAsyncHttpPerHost = 8;
    constexpr std::size_t kMaxHttpStreamsPerHost = 4;

    std::string reqStringField(lua_State* L, int tableIdx, const char* key, std::string fallback = {}) {
      lua_getfield(L, tableIdx, key);
      std::string out = lua_isstring(L, -1) ? std::string(lua_tostring(L, -1)) : std::move(fallback);
      lua_pop(L, 1);
      return out;
    }

    bool reqBoolField(lua_State* L, int tableIdx, const char* key, bool fallback) {
      lua_getfield(L, tableIdx, key);
      const bool out = lua_isnil(L, -1) ? fallback : (lua_toboolean(L, -1) != 0);
      lua_pop(L, 1);
      return out;
    }

    HttpRequest httpRequestFromTable(lua_State* L, int tableIdx) {
      HttpRequest request;
      request.url = reqStringField(L, tableIdx, "url");
      request.method = reqStringField(L, tableIdx, "method", "GET");
      request.body = reqStringField(L, tableIdx, "body");
      request.basicUsername = reqStringField(L, tableIdx, "basic_username");
      request.basicPassword = reqStringField(L, tableIdx, "basic_password");
      request.followRedirects = reqBoolField(L, tableIdx, "follow_redirects", false);
      request.allowInsecureTls = reqBoolField(L, tableIdx, "allow_insecure_tls", false);
      lua_getfield(L, tableIdx, "headers");
      if (lua_istable(L, -1)) {
        const int headersIdx = lua_gettop(L);
        const int count = lua_objlen(L, headersIdx);
        for (int i = 1; i <= count; ++i) {
          lua_rawgeti(L, headersIdx, i);
          if (lua_isstring(L, -1)) {
            request.headers.emplace_back(lua_tostring(L, -1));
          }
          lua_pop(L, 1);
        }
      }
      lua_pop(L, 1);
      return request;
    }

    int luau_http(lua_State* L) {
      luaL_checktype(L, 1, LUA_TTABLE);
      luaL_checktype(L, 2, LUA_TFUNCTION);
      auto& api = boundOwner<HttpApi>(L);

      HttpRequest request = httpRequestFromTable(L, 1);
      if (request.url.empty()) {
        lua_pushboolean(L, 0);
        return 1;
      }

      const int callbackRef = lua_ref(L, 2);
      const bool ok = api.startRequest(std::move(request), callbackRef);
      if (!ok) {
        lua_unref(L, callbackRef);
      }
      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    int luau_httpStreamStop(lua_State* L) {
      boundOwner<HttpApi>(L).stopStream(lua_tointeger(L, lua_upvalueindex(2)));
      return 0;
    }

    int luau_httpStream(lua_State* L) {
      luaL_checktype(L, 1, LUA_TTABLE);
      luaL_checktype(L, 2, LUA_TFUNCTION);
      luaL_checktype(L, 3, LUA_TFUNCTION);
      auto& api = boundOwner<HttpApi>(L);

      HttpRequest request = httpRequestFromTable(L, 1);
      if (request.url.empty()) {
        lua_pushnil(L);
        return 1;
      }

      const int lineRef = lua_ref(L, 2);
      const int closeRef = lua_ref(L, 3);
      const int streamKey = api.startStream(std::move(request), lineRef, closeRef);
      if (streamKey == 0) {
        lua_unref(L, lineRef);
        lua_unref(L, closeRef);
        lua_pushnil(L);
        return 1;
      }

      lua_createtable(L, 0, 1);
      lua_pushlightuserdata(L, &api);
      lua_pushinteger(L, streamKey);
      lua_pushcclosure(L, luau_httpStreamStop, "httpStreamStop", 2);
      lua_setfield(L, -2, "stop");
      return 1;
    }

    int luau_download(lua_State* L) {
      const std::string_view url = checkString(L, 1);
      const std::string_view dest = checkString(L, 2);
      luaL_checktype(L, 3, LUA_TFUNCTION);
      auto& api = boundOwner<HttpApi>(L);

      const int callbackRef = lua_ref(L, 3);
      const bool ok = api.startDownload(std::string(url), dest, callbackRef);
      if (!ok) {
        lua_unref(L, callbackRef);
      }
      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"http", luau_http},
        {"httpStream", luau_httpStream},
        {"download", luau_download},
    };
  } // namespace

  HttpApi::~HttpApi() {
    for (const auto& [streamKey, stream] : m_streams) {
      cancel(stream);
    }
  }

  void HttpApi::bindTo(lua_State* L) { bind(L, kFunctions, *this); }

  bool HttpApi::startRequest(HttpRequest request, int callbackRef) {
    if (m_client == nullptr || m_requests.size() >= kMaxAsyncHttpPerHost || !m_resultHandler) {
      return false;
    }
    m_requests.add(callbackRef);

    // HttpClient must be driven from the main loop; marshal there, then deliver the
    // response back through the handler (which enqueues onto the runtime thread).
    DeferredCall::callLater([client = m_client, request = std::move(request), handler = m_resultHandler,
                             hostId = m_context.hostId, callbackRef] mutable {
      client->request(std::move(request), [handler, hostId, callbackRef](HttpResponse response) {
        handler(
            hostId, callbackRef, response.transportOk, static_cast<int>(response.status), std::move(response.body),
            false
        );
      });
    });
    return true;
  }

  bool HttpApi::startDownload(std::string url, std::string_view destPath, int callbackRef) {
    if (m_client == nullptr
        || url.empty()
        || destPath.empty()
        || m_requests.size() >= kMaxAsyncHttpPerHost
        || !m_resultHandler) {
      return false;
    }
    m_requests.add(callbackRef);

    DeferredCall::callLater([client = m_client, url = std::move(url), destPath = m_context.resolvePath(destPath),
                             handler = m_resultHandler, hostId = m_context.hostId, callbackRef] {
      client->download(url, destPath, [handler, hostId, callbackRef](bool success) {
        handler(hostId, callbackRef, success, 0, std::string(), true);
      });
    });
    return true;
  }

  bool HttpApi::callResponseCallback(
      int callbackRef, bool ok, int status, const std::string& body, std::chrono::milliseconds budget
  ) {
    lua_State* L = m_context.thread;
    m_requests.take(L, callbackRef);
    lua_createtable(L, 0, 3);
    setTableBool(L, "ok", ok);
    setTableInteger(L, "status", status);
    setTableString(L, "body", body);
    return m_context.calls.call(L, "async http callback", 1, budget);
  }

  bool HttpApi::callDownloadCallback(int callbackRef, bool ok, std::chrono::milliseconds budget) {
    lua_State* L = m_context.thread;
    m_requests.take(L, callbackRef);
    lua_pushboolean(L, ok ? 1 : 0);
    return m_context.calls.call(L, "async download callback", 1, budget);
  }

  int HttpApi::startStream(HttpRequest request, int lineRef, int closeRef) {
    if (m_client == nullptr || m_streams.size() >= kMaxHttpStreamsPerHost || !m_streamEventHandler) {
      return 0;
    }

    const int streamKey = lineRef;
    auto control = std::make_shared<StreamControl>();
    m_streams.emplace(streamKey, Stream{lineRef, closeRef, control});

    // HttpClient must be driven from the main loop; marshal there. The chunk/close
    // lambdas run on the main loop and forward through the handler, which enqueues
    // onto the runtime thread.
    DeferredCall::callLater([client = m_client, request = std::move(request), handler = m_streamEventHandler,
                             hostId = m_context.hostId, streamKey, control] mutable {
      if (control->cancelled.load(std::memory_order_relaxed)) {
        return;
      }
      auto onData = [handler, hostId, streamKey, control,
                     buffer = std::make_shared<process::LineBuffer>()](std::string_view chunk) {
        if (control->cancelled.load(std::memory_order_relaxed)) {
          return;
        }
        buffer->append(chunk, [&](std::string line) { handler(hostId, streamKey, false, std::move(line), false, 0); });
      };
      auto onClose = [handler, hostId, streamKey, control](HttpStreamResult result) {
        if (control->cancelled.load(std::memory_order_relaxed)) {
          return;
        }
        handler(hostId, streamKey, true, std::string(), result.transportOk, static_cast<int>(result.status));
      };
      const auto id = client->startStream(std::move(request), std::move(onData), std::move(onClose));
      control->clientStreamId.store(id, std::memory_order_relaxed);
      if (id != 0 && control->cancelled.load(std::memory_order_relaxed)) {
        client->cancelStream(id); // a stop raced stream startup
      }
    });
    return streamKey;
  }

  void HttpApi::stopStream(int streamKey) {
    const auto it = m_streams.find(streamKey);
    if (it == m_streams.end()) {
      return;
    }
    const Stream stream = it->second;
    m_streams.erase(it);
    lua_unref(m_context.thread, stream.lineRef);
    lua_unref(m_context.thread, stream.closeRef);
    cancel(stream);
  }

  bool HttpApi::callStreamLineCallback(int streamKey, const std::string& line, std::chrono::milliseconds budget) {
    // Fires repeatedly; the refs are released when the stream closes or is stopped.
    lua_State* L = m_context.thread;
    lua_getref(L, m_streams.at(streamKey).lineRef);
    pushString(L, line);
    return m_context.calls.call(L, "http stream callback", 1, budget);
  }

  bool HttpApi::callStreamCloseCallback(int streamKey, bool ok, int status, std::chrono::milliseconds budget) {
    const auto it = m_streams.find(streamKey);
    const Stream stream = it->second;
    m_streams.erase(it);

    lua_State* L = m_context.thread;
    lua_getref(L, stream.closeRef);
    lua_unref(L, stream.lineRef);
    lua_unref(L, stream.closeRef);
    lua_createtable(L, 0, 2);
    setTableBool(L, "ok", ok);
    setTableInteger(L, "status", status);
    return m_context.calls.call(L, "http stream close callback", 1, budget);
  }

  void HttpApi::cancel(const Stream& stream) const {
    stream.control->cancelled.store(true, std::memory_order_relaxed);
    DeferredCall::callLater([client = m_client, control = stream.control] {
      const auto id = control->clientStreamId.load(std::memory_order_relaxed);
      if (id != 0) {
        client->cancelStream(id);
      }
    });
  }

} // namespace scripting
