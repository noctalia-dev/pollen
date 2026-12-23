#pragma once

#include <functional>
#include <string_view>

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // The plugin's own settings and the effective shell config.
  class SettingsApi {
  public:
    using ReadRecorder = std::function<void(std::string_view path)>;

    explicit SettingsApi(ApiModuleContext& context) : m_context(context) {}

    void bindTo(lua_State* L);
    // Called with every path platform.getSetting reads, so the owning runtime can react when
    // that part of the shell config changes.
    void setReadRecorder(ReadRecorder recorder) { m_readRecorder = std::move(recorder); }

    // Pushes the shell config value at `path`, or nil.
    void pushSetting(lua_State* L, std::string_view path) const;

  private:
    ApiModuleContext& m_context;
    ReadRecorder m_readRecorder;
  };

} // namespace scripting
