#pragma once

#include <chrono>
#include <expected>
#include <functional>
#include <nlohmann/json.hpp>
#include <poll.h>
#include <string>
#include <vector>

namespace pollen::desktop {

  class DesktopIpcServer {
  public:
    using ListProvider = std::function<std::expected<nlohmann::json, std::string>()>;
    using ActionHandler =
        std::function<std::expected<std::string, std::string>(const std::string& command, const std::string& cwd)>;

    struct ConfigBackend {
      std::function<nlohmann::json()> dump;
      std::function<std::expected<nlohmann::json, std::string>(
          const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll
      )>
          applyOverrides;
      std::function<std::expected<nlohmann::json, std::string>()> reload;
    };

    DesktopIpcServer(
        std::string socketPath, ConfigBackend config, ListProvider palettes = {}, ListProvider templates = {},
        ActionHandler action = {}
    );
    ~DesktopIpcServer();

    DesktopIpcServer(const DesktopIpcServer&) = delete;
    DesktopIpcServer& operator=(const DesktopIpcServer&) = delete;

    std::expected<void, std::string> start();
    void stop();
    int fd() const { return m_fd; }
    const std::string& socketPath() const { return m_socketPath; }

    void addPollFds(std::vector<pollfd>& fds) const;
    int pollTimeoutMs() const;
    void dispatchPoll(const std::vector<pollfd>& fds, std::size_t startIdx);
    nlohmann::json dispatch(const nlohmann::json& request);

  private:
    struct Client {
      int fd = -1;
      std::string readBuf;
      std::string writeBuf;
      std::size_t writeOffset = 0;
      std::chrono::steady_clock::time_point deadline;
      bool writing = false;
    };

    void acceptPending();
    void handleClientRead(Client& client, bool& closeClient);
    void handleClientWrite(Client& client, bool& closeClient);

    std::string m_socketPath;
    ConfigBackend m_config;
    ListProvider m_palettes;
    ListProvider m_templates;
    ActionHandler m_action;
    std::vector<Client> m_clients;
    int m_fd = -1;
    bool m_bound = false;
  };

} // namespace pollen::desktop
