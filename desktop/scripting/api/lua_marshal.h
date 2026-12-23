#pragma once

#include "lua.h"
#include "lualib.h"

#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// Moves values between the Luau stack and C++ for the platform.* modules.
namespace scripting {

  // The view stays valid while the string is reachable from Lua.
  std::string_view checkString(lua_State* L, int index);
  void pushString(lua_State* L, std::string_view value);

  // Set a field of the table on top of the stack.
  void setTableInteger(lua_State* L, const char* key, int value);
  void setTableNumber(lua_State* L, const char* key, double value);
  void setTableString(lua_State* L, const char* key, const std::string& value);
  void setTableBool(lua_State* L, const char* key, bool value);

  // Pushes an optional as a number, or leaves the key absent (nil) when it has no value, which is
  // the Luau-idiomatic way to say "this machine has no such sensor".
  template <typename T> void setTableOptionalNumber(lua_State* L, const char* key, const std::optional<T>& value) {
    if (!value.has_value()) {
      return;
    }
    setTableNumber(L, key, static_cast<double>(*value));
  }

  // Values cross runtimes as JSON. Nesting deeper than 32 levels becomes null.
  nlohmann::json luaToJson(lua_State* L, int idx, int depth = 0);
  void jsonToLua(lua_State* L, const nlohmann::json& json);

  void bindFunctions(lua_State* L, std::span<const luaL_Reg> functions, void* owner);

  // Adds `functions` to the table on top of the stack, each closed over `owner`.
  template <typename T> void bind(lua_State* L, std::span<const luaL_Reg> functions, T& owner) {
    bindFunctions(L, functions, &owner);
  }

  // Same, into a new table stored as field `name`.
  template <typename T> void bindTable(lua_State* L, const char* name, std::span<const luaL_Reg> functions, T& owner) {
    lua_createtable(L, 0, static_cast<int>(functions.size()));
    bindFunctions(L, functions, &owner);
    lua_setfield(L, -2, name);
  }

  // The owner bind() closed the running function over; T must be the type it was bound with.
  template <typename T> T& boundOwner(lua_State* L) {
    return *static_cast<T*>(lua_tolightuserdata(L, lua_upvalueindex(1)));
  }

} // namespace scripting
