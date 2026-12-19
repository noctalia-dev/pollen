#include "backends/desktop/store.h"

namespace pollen::desktop {

  Store::Store(std::string socket) : m_socket(socket.empty() ? ipc::socketPath() : std::move(socket)) {}

  ipc::Deadline Store::deadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(2); }

  std::expected<nlohmann::json, std::string> Store::dump() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    return ipc::configDump(m_socket, deadline());
  }

  std::expected<nlohmann::json, std::string>
  Store::applyOverrides(const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll) const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    return ipc::configOverrides(m_socket, set, unset, unsetAll, deadline());
  }

  std::expected<std::vector<std::string>, std::string> Store::paletteNames() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    auto reply = ipc::palettes(m_socket, deadline());
    if (!reply) {
      return std::unexpected(reply.error());
    }
    std::vector<std::string> names;
    names.reserve(reply->size());
    for (const auto& entry : *reply) {
      if (entry.is_object() && entry.contains("name") && entry["name"].is_string()) {
        names.push_back(entry["name"].get<std::string>());
      }
    }
    return names;
  }

  std::expected<nlohmann::json, std::string> Store::templates() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    return ipc::templates(m_socket, deadline());
  }

} // namespace pollen::desktop
