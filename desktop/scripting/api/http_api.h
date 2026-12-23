#pragma once

#include "scripting/api/callback_refs.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>

class HttpClient;
struct HttpRequest;

namespace scripting {

  struct ApiModuleContext;

  // Requests, downloads and streaming responses through the main-thread HttpClient. Streams are cancelled with this
  // module.
  class HttpApi {
  public:
    // The handlers run on the main thread. `isDownload` selects callDownloadCallback() over callResponseCallback().
    using ResultHandler = std::function<
        void(std::uint64_t hostId, int callbackRef, bool ok, int status, std::string body, bool isDownload)>;
    using StreamEventHandler =
        std::function<void(std::uint64_t hostId, int streamKey, bool closed, std::string line, bool ok, int status)>;

    HttpApi(ApiModuleContext& context, HttpClient* client) : m_context(context), m_client(client) {}
    ~HttpApi();

    HttpApi(const HttpApi&) = delete;
    HttpApi& operator=(const HttpApi&) = delete;

    void bindTo(lua_State* L);
    void setResultHandler(ResultHandler handler) { m_resultHandler = std::move(handler); }
    void setStreamEventHandler(StreamEventHandler handler) { m_streamEventHandler = std::move(handler); }

    [[nodiscard]] bool startRequest(HttpRequest request, int callbackRef);
    [[nodiscard]] bool startDownload(std::string url, std::string_view destPath, int callbackRef);
    bool hasCallback(int callbackRef) const { return m_requests.contains(callbackRef); }
    bool callResponseCallback(
        int callbackRef, bool ok, int status, const std::string& body, std::chrono::milliseconds budget
    );
    bool callDownloadCallback(int callbackRef, bool ok, std::chrono::milliseconds budget);

    // Each received line goes to the line callback; the close callback fires exactly once when the transfer ends,
    // unless the stream was stopped. Returns the stream key (> 0, the line ref), or 0 on failure, when the caller
    // keeps both refs.
    [[nodiscard]] int startStream(HttpRequest request, int lineRef, int closeRef);
    void stopStream(int streamKey);
    bool hasStream(int streamKey) const { return m_streams.contains(streamKey); }
    bool callStreamLineCallback(int streamKey, const std::string& line, std::chrono::milliseconds budget);
    bool callStreamCloseCallback(int streamKey, bool ok, int status, std::chrono::milliseconds budget);

  private:
    // Shared with the main-loop stream lambdas: the HttpClient stream id once known,
    // and a cancelled flag so a stop that races stream startup still cancels.
    struct StreamControl {
      std::atomic<std::uint64_t> clientStreamId{0};
      std::atomic<bool> cancelled{false};
    };
    struct Stream {
      int lineRef = 0;
      int closeRef = 0;
      std::shared_ptr<StreamControl> control;
    };

    void cancel(const Stream& stream) const;

    ApiModuleContext& m_context;
    HttpClient* m_client;
    CallbackRefs m_requests;
    std::unordered_map<int, Stream> m_streams; // keyed by stream key (line ref)
    ResultHandler m_resultHandler;
    StreamEventHandler m_streamEventHandler;
  };

} // namespace scripting
