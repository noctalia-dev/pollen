#pragma once

#include <chrono>
#include <expected>
#include <memory>
#include <poll.h>
#include <string>
#include <string_view>
#include <vector>

class IpcService;

namespace pollen::desktop {

  class DesktopIpcServer {
  public:
    DesktopIpcServer(std::string socketPath, IpcService& commands);
    ~DesktopIpcServer();

    DesktopIpcServer(const DesktopIpcServer&) = delete;
    DesktopIpcServer& operator=(const DesktopIpcServer&) = delete;

    std::expected<void, std::string> start();
    void stop();
    void configChanged();
    void paletteChanged();
    int fd() const { return m_fd; }
    const std::string& socketPath() const { return m_socketPath; }

    void addPollFds(std::vector<pollfd>& fds) const;
    int pollTimeoutMs() const;
    void dispatchPoll(const std::vector<pollfd>& fds, std::size_t startIdx);

  private:
    struct ReadBuffer;
    struct Client {
      int fd = -1;
      std::unique_ptr<ReadBuffer> readBuf;
      std::string writeBuf;
      std::size_t writeOffset = 0;
      std::chrono::steady_clock::time_point deadline;
      bool writing = false;
      bool subscribed = false;
    };

    void broadcast(std::string_view frame);
    void acceptPending();
    void handleClientRead(Client& client, bool& closeClient);
    void handleClientWrite(Client& client, bool& closeClient);

    std::string m_socketPath;
    IpcService& m_commands;
    std::vector<Client> m_clients;
    int m_fd = -1;
    bool m_bound = false;
  };

} // namespace pollen::desktop
