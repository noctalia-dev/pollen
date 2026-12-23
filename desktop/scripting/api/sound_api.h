#pragma once

#include <chrono>
#include <string>
#include <string_view>
#include <unordered_map>

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // platform.sound: named sounds this entry loaded, unloaded with this module.
  class SoundApi {
  public:
    explicit SoundApi(ApiModuleContext& context) : m_context(context) {}
    ~SoundApi();

    SoundApi(const SoundApi&) = delete;
    SoundApi& operator=(const SoundApi&) = delete;

    void bindTo(lua_State* L);

    // False while a sound of the same name is still loading.
    [[nodiscard]] bool load(std::string name, std::string_view path, int callbackRef);
    bool hasLoadCallback(int callbackRef) const { return m_loads.contains(callbackRef); }
    // Calls cb(ok, error).
    bool callLoadCallback(int callbackRef, bool ok, const std::string& error, std::chrono::milliseconds budget);

  private:
    ApiModuleContext& m_context;
    std::unordered_map<int, std::string> m_loads; // callback ref to sound name
  };

} // namespace scripting
