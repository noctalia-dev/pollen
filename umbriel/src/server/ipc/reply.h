#pragma once

#include <nlohmann/json.hpp>
#include <span>
#include <string>
#include <utility>

namespace umbriel {

  // A request's `args` array, one string per CLI word.
  using IpcArgs = std::span<const std::string>;

  // Every reply is one of these two objects.
  inline nlohmann::json ipcOk(nlohmann::json value = nullptr) {
    return nlohmann::json::object({{"ok", std::move(value)}});
  }
  inline nlohmann::json ipcError(std::string message) { return nlohmann::json::object({{"err", std::move(message)}}); }

  // One line of output. Clients choose some of the text, such as app IDs and layer namespaces, and it may not be valid
  // UTF-8: replace what is not, because dump() throws on it by default and nothing below the event loop catches that.
  inline std::string ipcLine(const nlohmann::json& value) {
    return value.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
  }

} // namespace umbriel
