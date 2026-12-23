#include "scripting/api/media_api.h"

#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"

#include <cmath>

namespace scripting {

  namespace {
    // mediaPlayer() -> the shell's active MPRIS player (same choice as the bar media widget), or nil
    // when there is none.
    //
    //   { busName, identity, desktopEntry, status, trackId, title, artists, album, url, artUrl,
    //     positionMs, lengthMs, rate }
    //
    // The service projects position at read time using the same clock as the bar.
    int luau_mediaPlayer(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      const auto player = context.shell.mediaPlayer();
      if (!player) {
        lua_pushnil(L);
        return 1;
      }
      lua_createtable(L, 0, 13);
      setTableString(L, "busName", player->busName);
      setTableString(L, "identity", player->identity);
      setTableString(L, "desktopEntry", player->desktopEntry);
      setTableString(L, "status", player->playbackStatus);
      setTableString(L, "trackId", player->trackId);
      setTableString(L, "title", player->title);
      lua_createtable(L, static_cast<int>(player->artists.size()), 0);
      int index = 1;
      for (const auto& artist : player->artists) {
        pushString(L, artist);
        lua_rawseti(L, -2, index);
        ++index;
      }
      lua_setfield(L, -2, "artists");
      setTableString(L, "album", player->album);
      setTableString(L, "url", player->sourceUrl);
      setTableString(L, "artUrl", player->artUrl);
      setTableNumber(L, "positionMs", static_cast<double>(player->positionUs) / 1000.0);
      setTableNumber(L, "lengthMs", static_cast<double>(player->lengthUs) / 1000.0);
      setTableNumber(L, "rate", player->rate);
      return 1;
    }

    // platform.media.playPause() / play() / pause() / stop() / next() / previous(): transport on the
    // active player (the same player as platform.mediaPlayer() and the bar media widget).
    template <ScriptMediaCommand Command> int luau_media_transport(lua_State* L) {
      boundOwner<ApiModuleContext>(L).queue(
          {.kind = ScriptSideEffectKind::MediaCommand, .number = 0.0, .mediaCommand = Command}
      );
      return 0;
    }

    // platform.media.seek(offsetMs): relative. platform.media.setPosition(positionMs): absolute.
    template <ScriptMediaCommand Command> int luau_media_position(lua_State* L) {
      const double milliseconds = luaL_checknumber(L, 1);
      if (!std::isfinite(milliseconds)) {
        luaL_argerror(L, 1, "must be a finite number of milliseconds");
      }
      boundOwner<ApiModuleContext>(L).queue(
          {.kind = ScriptSideEffectKind::MediaCommand, .number = milliseconds, .mediaCommand = Command}
      );
      return 0;
    }

    constexpr luaL_Reg kFunctions[] = {{"mediaPlayer", luau_mediaPlayer}};
    constexpr luaL_Reg kMediaFunctions[] = {
        {"playPause", luau_media_transport<ScriptMediaCommand::PlayPause>},
        {"play", luau_media_transport<ScriptMediaCommand::Play>},
        {"pause", luau_media_transport<ScriptMediaCommand::Pause>},
        {"stop", luau_media_transport<ScriptMediaCommand::Stop>},
        {"next", luau_media_transport<ScriptMediaCommand::Next>},
        {"previous", luau_media_transport<ScriptMediaCommand::Previous>},
        {"seek", luau_media_position<ScriptMediaCommand::Seek>},
        {"setPosition", luau_media_position<ScriptMediaCommand::SetPosition>},
    };
  } // namespace

  void bindMediaApi(lua_State* L, ApiModuleContext& context) {
    bind(L, kFunctions, context);
    bindTable(L, "media", kMediaFunctions, context);
  }

} // namespace scripting
