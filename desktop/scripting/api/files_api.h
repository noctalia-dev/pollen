#pragma once

#include "scripting/api/callback_refs.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace scripting {

  struct ApiModuleContext;

  // Reading, writing and listing files, the plugin's own directories and loading fonts.
  class FilesApi {
  public:
    using ReadResultHandler =
        std::function<void(std::uint64_t hostId, int callbackRef, bool ok, std::string data, std::string error)>;

    explicit FilesApi(ApiModuleContext& context) : m_context(context) {}

    void bindTo(lua_State* L);
    // The handler runs on an IO thread.
    void setReadResultHandler(ReadResultHandler handler) { m_readResultHandler = std::move(handler); }

    [[nodiscard]] bool startRead(std::string_view path, int callbackRef);
    bool hasReadCallback(int callbackRef) const { return m_reads.contains(callbackRef); }
    // Calls cb(data, error).
    bool callReadCallback(
        int callbackRef, bool ok, const std::string& data, const std::string& error, std::chrono::milliseconds budget
    );

  private:
    ApiModuleContext& m_context;
    CallbackRefs m_reads;
    ReadResultHandler m_readResultHandler;
  };

} // namespace scripting
