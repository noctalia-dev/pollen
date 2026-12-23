#include "scripting/api/files_api.h"

#include "render/text/font_registry.h"
#include "scripting/api/api_module_context.h"
#include "scripting/api/lua_marshal.h"
#include "scripting/plugin_source_paths.h"
#include "scripting/script_io_pool.h"
#include "util/file_utils.h"

#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>
#include <unistd.h>

namespace scripting {

  namespace {
    constexpr std::size_t kMaxAsyncFileReadsPerHost = 4;
    constexpr std::size_t kMaxAsyncFileBytes = 4 * 1024 * 1024;

    int luau_readFile(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      const ScriptCaller::CrossingScope budgetScope(context.calls, "readFile", path);
      std::ifstream file(context.resolvePath(path), std::ios::binary);
      if (!file) {
        lua_pushnil(L);
        lua_pushstring(L, "cannot open file");
        return 2;
      }
      std::ostringstream ss;
      ss << file.rdbuf();
      const std::string contents = ss.str();
      pushString(L, contents);
      return 1;
    }

    int luau_loadFont(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      const ScriptCaller::CrossingScope budgetScope(context.calls, "loadFont", path);
      const std::string family = text::registerFontFile(context.resolvePath(path));
      if (family.empty()) {
        lua_pushnil(L);
        lua_pushstring(L, "failed to load font");
        return 2;
      }
      pushString(L, family);
      return 1;
    }

    int luau_writeFile(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      const std::string_view data = checkString(L, 2);
      auto& context = boundOwner<ApiModuleContext>(L);
      const ScriptCaller::CrossingScope budgetScope(context.calls, "writeFile", path);
      // New files are owner-only from creation; replacing a file keeps its existing mode.
      const std::filesystem::path target = context.resolvePath(path);
      const int fd = ::open(target.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
      if (fd < 0) {
        lua_pushboolean(L, 0);
        lua_pushstring(L, "cannot open file for writing");
        return 2;
      }
      bool ok = true;
      size_t written = 0;
      while (written < data.size()) {
        const ssize_t n = ::write(fd, data.data() + written, data.size() - written);
        if (n < 0) {
          if (errno == EINTR) {
            continue;
          }
          ok = false;
          break;
        }
        written += static_cast<size_t>(n);
      }
      if (::close(fd) != 0) {
        ok = false;
      }
      lua_pushboolean(L, ok ? 1 : 0);
      return 1;
    }

    int luau_mkdirAll(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      const ScriptCaller::CrossingScope budgetScope(context.calls, "mkdirAll", path);
      const std::filesystem::path dir = context.resolvePath(path);
      std::error_code ec;
      std::filesystem::create_directories(dir, ec);
      if (ec) {
        lua_pushboolean(L, 0);
        lua_pushstring(L, ec.message().c_str());
        return 2;
      }
      if (!std::filesystem::is_directory(dir, ec)) {
        lua_pushboolean(L, 0);
        lua_pushstring(L, "path exists and is not a directory");
        return 2;
      }
      lua_pushboolean(L, 1);
      return 1;
    }

    int luau_removeFile(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      const ScriptCaller::CrossingScope budgetScope(context.calls, "removeFile", path);
      const std::filesystem::path file = context.resolvePath(path);
      std::error_code ec;
      if (std::filesystem::is_directory(file, ec)) {
        lua_pushboolean(L, 0);
        lua_pushstring(L, "is a directory");
        return 2;
      }
      if (!std::filesystem::remove(file, ec)) {
        lua_pushboolean(L, 0);
        lua_pushstring(L, ec ? ec.message().c_str() : "no such file");
        return 2;
      }
      lua_pushboolean(L, 1);
      return 1;
    }

    int luau_renameFile(lua_State* L) {
      const std::string_view from = checkString(L, 1);
      const std::string_view to = checkString(L, 2);
      auto& context = boundOwner<ApiModuleContext>(L);
      const ScriptCaller::CrossingScope budgetScope(context.calls, "renameFile", from);
      std::error_code ec;
      std::filesystem::rename(context.resolvePath(from), context.resolvePath(to), ec);
      if (ec) {
        lua_pushboolean(L, 0);
        lua_pushstring(L, ec.message().c_str());
        return 2;
      }
      lua_pushboolean(L, 1);
      return 1;
    }

    int luau_fileExists(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      const ScriptCaller::CrossingScope budgetScope(context.calls, "fileExists", path);
      std::error_code ec;
      lua_pushboolean(L, std::filesystem::exists(context.resolvePath(path), ec) ? 1 : 0);
      return 1;
    }

    int luau_fileInfo(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      const ScriptCaller::CrossingScope budgetScope(context.calls, "fileInfo", path);
      const std::filesystem::path target = context.resolvePath(path);
      std::error_code ec;
      const auto status = std::filesystem::status(target, ec);
      if (ec || !std::filesystem::exists(status)) {
        lua_pushnil(L);
        lua_pushstring(L, "no such path");
        return 2;
      }
      const bool isDir = std::filesystem::is_directory(status);
      double size = 0.0;
      if (!isDir) {
        if (const auto bytes = std::filesystem::file_size(target, ec); !ec) {
          size = static_cast<double>(bytes);
        }
      }
      double mtime = 0.0;
      if (const auto writeTime = std::filesystem::last_write_time(target, ec); !ec) {
        const auto sysTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
            writeTime - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now()
        );
        mtime = std::chrono::duration<double>(sysTime.time_since_epoch()).count();
      }
      lua_createtable(L, 0, 3);
      lua_pushnumber(L, size);
      lua_setfield(L, -2, "size");
      lua_pushnumber(L, mtime);
      lua_setfield(L, -2, "mtime");
      lua_pushboolean(L, isDir ? 1 : 0);
      lua_setfield(L, -2, "isDir");
      return 1;
    }

    int luau_listDir(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      auto& context = boundOwner<ApiModuleContext>(L);
      const ScriptCaller::CrossingScope budgetScope(context.calls, "listDir", path);
      const std::filesystem::path dir = context.resolvePath(path);
      std::error_code ec;
      if (!std::filesystem::is_directory(dir, ec)) {
        lua_pushnil(L);
        lua_pushstring(L, "not a directory");
        return 2;
      }
      lua_createtable(L, 0, 0);
      int index = 1;
      for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) {
          break;
        }
        const std::string name = entry.path().filename().string();
        pushString(L, name);
        lua_rawseti(L, -2, index++);
      }
      return 1;
    }

    int luau_pluginDir(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      const std::string dir = context.pluginDir.string();
      pushString(L, dir);
      return 1;
    }

    int luau_pluginDataDir(lua_State* L) {
      auto& context = boundOwner<ApiModuleContext>(L);
      const std::string dir = plugin_paths::pluginDataDir(context.pluginId);
      if (dir.empty()) {
        lua_pushnil(L);
        lua_pushstring(L, "no state directory");
        return 2;
      }
      std::error_code ec;
      std::filesystem::create_directories(dir, ec);
      if (!ec) {
        // Plugin data often holds private state; keep it owner-only.
        std::filesystem::permissions(
            dir, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace, ec
        );
      }
      if (ec) {
        lua_pushnil(L);
        lua_pushstring(L, ec.message().c_str());
        return 2;
      }
      pushString(L, dir);
      return 1;
    }

    int luau_expandPath(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      const std::string expanded = FileUtils::expandUserPath(std::string(path)).string();
      pushString(L, expanded);
      return 1;
    }

    int luau_readFileAsync(lua_State* L) {
      const std::string_view path = checkString(L, 1);
      luaL_checktype(L, 2, LUA_TFUNCTION);
      auto& api = boundOwner<FilesApi>(L);

      const int callbackRef = lua_ref(L, 2);
      const bool accepted = api.startRead(path, callbackRef);
      if (!accepted) {
        lua_unref(L, callbackRef);
      }
      lua_pushboolean(L, accepted ? 1 : 0);
      return 1;
    }

    constexpr luaL_Reg kFunctions[] = {
        {"readFile", luau_readFile},     {"loadFont", luau_loadFont},           {"writeFile", luau_writeFile},
        {"mkdirAll", luau_mkdirAll},     {"removeFile", luau_removeFile},       {"renameFile", luau_renameFile},
        {"fileExists", luau_fileExists}, {"fileInfo", luau_fileInfo},           {"listDir", luau_listDir},
        {"pluginDir", luau_pluginDir},   {"pluginDataDir", luau_pluginDataDir}, {"expandPath", luau_expandPath},
    };

    constexpr luaL_Reg kAsyncFunctions[] = {
        {"readFileAsync", luau_readFileAsync},
    };
  } // namespace

  void FilesApi::bindTo(lua_State* L) {
    bind(L, kFunctions, m_context);
    bind(L, kAsyncFunctions, *this);
  }

  bool FilesApi::startRead(std::string_view path, int callbackRef) {
    if (m_reads.size() >= kMaxAsyncFileReadsPerHost) {
      return false;
    }
    auto handler = m_readResultHandler;
    if (!handler) {
      return false;
    }

    m_reads.add(callbackRef);
    const bool queued =
        ScriptIoPool::instance().post([hostId = m_context.hostId, callbackRef, path = m_context.resolvePath(path),
                                       handler = std::move(handler)] mutable {
          std::ifstream file(path, std::ios::binary);
          if (!file) {
            handler(hostId, callbackRef, false, {}, "cannot open file");
            return;
          }

          std::string contents(kMaxAsyncFileBytes + 1, '\0');
          file.read(contents.data(), static_cast<std::streamsize>(contents.size()));
          const auto read = file.gcount();
          if (file.bad()) {
            handler(hostId, callbackRef, false, {}, "cannot read file");
            return;
          }
          if (read > static_cast<std::streamsize>(kMaxAsyncFileBytes)) {
            handler(hostId, callbackRef, false, {}, "file too large");
            return;
          }
          contents.resize(static_cast<std::size_t>(read));
          handler(hostId, callbackRef, true, std::move(contents), {});
        });
    if (!queued) {
      m_reads.forget(callbackRef);
      return false;
    }
    return true;
  }

  bool FilesApi::callReadCallback(
      int callbackRef, bool ok, const std::string& data, const std::string& error, std::chrono::milliseconds budget
  ) {
    lua_State* L = m_context.thread;
    m_reads.take(L, callbackRef);
    if (ok) {
      pushString(L, data);
      lua_pushnil(L);
    } else {
      lua_pushnil(L);
      pushString(L, error);
    }
    return m_context.calls.call(L, "async file callback", 2, budget);
  }

} // namespace scripting
