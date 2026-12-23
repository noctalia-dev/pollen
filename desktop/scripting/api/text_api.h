#pragma once

#include "scripting/plugin_i18n.h"

struct lua_State;

namespace scripting {

  struct ApiModuleContext;

  // The plugin's translations, string helpers, fuzzy matching and JSON.
  class TextApi {
  public:
    explicit TextApi(ApiModuleContext& context);

    void bindTo(lua_State* L);

  private:
    ApiModuleContext& m_context;
    PluginTranslationCatalog m_translations;
  };

} // namespace scripting
