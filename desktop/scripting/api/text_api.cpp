#include "scripting/api/text_api.h"

#include "launcher/fuzzy_match.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"
#include "util/string_utils.h"

#include <cmath>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <unordered_map>

namespace scripting {

  namespace {
    std::string numberToString(double n) {
      if (std::isfinite(n) && n == std::floor(n)) {
        return std::to_string(static_cast<long long>(n));
      }
      return std::to_string(n);
    }

    // Read an optional `{ name = value }` substitutions table at stack index `idx`.
    std::unordered_map<std::string, std::string> readSubstTable(lua_State* L, int idx) {
      std::unordered_map<std::string, std::string> subst;
      if (lua_gettop(L) < idx || !lua_istable(L, idx)) {
        return subst;
      }
      lua_pushnil(L);
      while (lua_next(L, idx) != 0) {
        if (lua_type(L, -2) == LUA_TSTRING) {
          std::string value;
          if (lua_type(L, -1) == LUA_TSTRING) {
            size_t vlen = 0;
            const char* vs = lua_tolstring(L, -1, &vlen);
            value.assign(vs, vlen);
          } else if (lua_type(L, -1) == LUA_TNUMBER) {
            value = numberToString(lua_tonumber(L, -1));
          } else if (lua_type(L, -1) == LUA_TBOOLEAN) {
            value = lua_toboolean(L, -1) != 0 ? "true" : "false";
          }
          subst.emplace(lua_tostring(L, -2), std::move(value));
        }
        lua_pop(L, 1);
      }
      return subst;
    }

    int luau_tr(lua_State* L) {
      const std::string_view key = checkString(L, 1);
      const auto& translations = boundOwner<PluginTranslationCatalog>(L);
      const auto subst = readSubstTable(L, 2);
      const std::string result = translations.translate(key, subst);
      pushString(L, result);
      return 1;
    }

    int luau_trp(lua_State* L) {
      const std::string_view key = checkString(L, 1);
      const double count = luaL_checknumber(L, 2);
      const auto& translations = boundOwner<PluginTranslationCatalog>(L);
      auto subst = readSubstTable(L, 3);
      subst.insert_or_assign("count", numberToString(count));

      const std::string base(key);
      // Plural selection: prefer `<key>.one` / `<key>.other`, else the bare key.
      const std::string variant = base + (count == 1.0 ? ".one" : ".other");
      const std::string useKey = translations.has(variant) ? variant : base;
      const std::string result = translations.translate(useKey, subst);
      pushString(L, result);
      return 1;
    }

    int luau_fuzzyScore(lua_State* L) {
      const std::string_view pattern = checkString(L, 1);
      const std::string_view text = checkString(L, 2);

      const double score = FuzzyMatch::score(pattern, text);
      if (!FuzzyMatch::isMatch(score)) {
        lua_pushnil(L);
        return 1;
      }
      lua_pushnumber(L, score);
      return 1;
    }

    int luau_string_trim(lua_State* L) {
      const std::string_view str = checkString(L, 1);
      const std::string out = StringUtils::trim(str);
      pushString(L, out);
      return 1;
    }

    int luau_string_urlEncode(lua_State* L) {
      const std::string_view str = checkString(L, 1);
      const std::string out = StringUtils::urlEncode(str);
      pushString(L, out);
      return 1;
    }

    int luau_string_urlDecode(lua_State* L) {
      const std::string_view str = checkString(L, 1);
      const std::string out = StringUtils::urlDecode(str);
      pushString(L, out);
      return 1;
    }

    int luau_json_decode(lua_State* L) {
      const std::string_view str = checkString(L, 1);
      const ScriptCaller::CrossingScope budgetScope(boundOwner<ApiModuleContext>(L).calls, "json.decode", {});
      try {
        jsonToLua(L, nlohmann::json::parse(str));
        return 1;
      } catch (const nlohmann::json::exception& e) {
        lua_pushnil(L);
        lua_pushstring(L, e.what());
        return 2;
      }
    }

    int luau_json_encode(lua_State* L) {
      const nlohmann::json value = lua_gettop(L) >= 1 ? luaToJson(L, 1) : nlohmann::json(nullptr);
      const bool pretty = lua_toboolean(L, 2) != 0;
      const ScriptCaller::CrossingScope budgetScope(boundOwner<ApiModuleContext>(L).calls, "json.encode", {});
      try {
        const std::string out = value.dump(pretty ? 2 : -1);
        pushString(L, out);
        return 1;
      } catch (const nlohmann::json::exception& e) {
        lua_pushnil(L);
        lua_pushstring(L, e.what());
        return 2;
      }
    }

    constexpr luaL_Reg kTranslationFunctions[] = {
        {"tr", luau_tr},
        {"trp", luau_trp},
    };
    constexpr luaL_Reg kFunctions[] = {{"fuzzyScore", luau_fuzzyScore}};
    constexpr luaL_Reg kStringFunctions[] = {
        {"trim", luau_string_trim},
        {"urlEncode", luau_string_urlEncode},
        {"urlDecode", luau_string_urlDecode},
    };
    constexpr luaL_Reg kJsonFunctions[] = {
        {"decode", luau_json_decode},
        {"encode", luau_json_encode},
    };
  } // namespace

  TextApi::TextApi(ApiModuleContext& context) : m_context(context) { m_translations.load(context.pluginDir); }

  void TextApi::bindTo(lua_State* L) {
    bind(L, kTranslationFunctions, m_translations);
    bind(L, kFunctions, m_context);
    bindTable(L, "string", kStringFunctions, m_context);
    bindTable(L, "json", kJsonFunctions, m_context);
  }

} // namespace scripting
