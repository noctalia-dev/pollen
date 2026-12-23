#include "umbriel/umbriel_runtime.h"

#include "core/log.h"
#include "ipc/exchange.h"
#include "umbriel-ipc/client.h"
#include "umbriel/umbriel_event_handler.h"
#include "umbriel/unix_socket.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <iterator>
#include <optional>
#include <sys/socket.h>
#include <unistd.h>

namespace compositors::umbriel {

  namespace {

    constexpr Logger kLog("umbriel_runtime");
    constexpr auto kReconnectInitial = std::chrono::seconds(2);
    constexpr auto kReconnectMax = std::chrono::seconds(30);
    constexpr std::size_t kReadBufferMaxBytes = 1024U * 1024U;
    constexpr std::string_view kEventStreamRequest =
        R"({"cmd":"subscribe","events":["windows","overview","keyboard_layout","workspaces"]})";

  } // namespace

  bool UmbrielRuntime::available() const {
    ensureResolved();
    return !m_socketPath.empty();
  }

  const std::string& UmbrielRuntime::socketPath() const {
    ensureResolved();
    return m_socketPath;
  }

  std::optional<nlohmann::json> UmbrielRuntime::requestCommand(std::string_view cmd) const {
    nlohmann::json request = nlohmann::json::object();
    request["cmd"] = cmd;
    return send(request);
  }

  std::optional<nlohmann::json> UmbrielRuntime::send(const nlohmann::json& request) const {
    ensureResolved();
    auto payload = request.dump();
    payload.push_back('\n');

    const auto reply = exchange(m_socketPath, payload, kIpcRequestTimeout);
    if (!reply.json.has_value() || !reply.json->is_object()) {
      return std::nullopt;
    }
    if (reply.json->contains("err") || !reply.json->contains("ok")) {
      return std::nullopt;
    }
    return reply.json;
  }

  bool UmbrielRuntime::requestAction(std::string_view action, nlohmann::json fields) const {
    fields["cmd"] = "action";
    fields["action"] = action;
    return send(fields).has_value();
  }

  std::string findSocketPath() { return pollen::umbriel::ipc::socketPath(); }

  IpcReply exchange(const std::string& socketPath, std::string_view payload, std::chrono::milliseconds timeout) {
    if (socketPath.empty() || payload.empty()) {
      return {IpcReply::Status::Unavailable, std::nullopt};
    }
    const auto reply =
        pollen::ipc::exchange("Umbriel", socketPath, payload, std::chrono::steady_clock::now() + timeout);
    if (!reply) {
      return {IpcReply::Status::ReadFailed, std::nullopt};
    }
    if (reply->empty()) {
      return {IpcReply::Status::NoResponse, std::nullopt};
    }
    nlohmann::json parsed = nlohmann::json::parse(*reply, nullptr, false);
    if (parsed.is_discarded()) {
      return {IpcReply::Status::InvalidJson, std::nullopt};
    }
    return {IpcReply::Status::Replied, std::move(parsed)};
  }

  UmbrielRuntime::~UmbrielRuntime() { closeSocket(false); }

  void UmbrielRuntime::cleanup() {
    closeSocket(false);
    m_readBuffer.clear();
    m_reconnectBackoff = kReconnectInitial;
    notifyStreamReset();
  }

  void UmbrielRuntime::registerEventHandler(UmbrielEventHandler* handler) {
    if (handler == nullptr || std::ranges::contains(m_eventHandlers, handler)) {
      return;
    }
    m_eventHandlers.push_back(handler);
    if (available()) {
      connectIfNeeded();
    }
  }

  void UmbrielRuntime::unregisterEventHandler(UmbrielEventHandler* handler) { std::erase(m_eventHandlers, handler); }

  void UmbrielRuntime::dispatchEvent(std::string_view event, const nlohmann::json& data) const {
    for (auto* handler : m_eventHandlers) {
      if (handler != nullptr) {
        handler->handleEvent(event, data);
      }
    }
  }

  void UmbrielRuntime::notifyStreamReset() const {
    for (auto* handler : m_eventHandlers) {
      if (handler != nullptr) {
        handler->handleStreamReset();
      }
    }
  }

  void UmbrielRuntime::doAddPollFds(std::vector<pollfd>& fds) {
    if (m_eventSocketFd >= 0) {
      fds.push_back({.fd = m_eventSocketFd, .events = POLLIN | POLLHUP | POLLERR, .revents = 0});
    }
  }

  int UmbrielRuntime::pollTimeoutMs() const {
    if (m_eventSocketFd >= 0 || !available()) {
      return -1;
    }
    if (m_nextReconnectAt.time_since_epoch().count() == 0) {
      return 0;
    }
    const auto remaining =
        std::chrono::ceil<std::chrono::milliseconds>(m_nextReconnectAt - std::chrono::steady_clock::now()).count();
    return static_cast<int>(std::max<std::int64_t>(0, remaining));
  }

  void UmbrielRuntime::dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) {
    if (!available()) {
      return;
    }
    if (m_eventSocketFd < 0) {
      // No fd was added; still drive the reconnect timer without reading another source's pollfd.
      connectIfNeeded();
      return;
    }
    if (startIdx >= fds.size() || fds[startIdx].fd != m_eventSocketFd) {
      return;
    }
    const short revents = fds[startIdx].revents;
    if ((revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
      closeSocket(true);
      return;
    }
    if ((revents & POLLIN) != 0) {
      readSocket();
    }
  }

  void UmbrielRuntime::connectIfNeeded() {
    ensureResolved();
    if (m_eventSocketFd >= 0 || m_socketPath.empty()) {
      return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (m_nextReconnectAt.time_since_epoch().count() != 0 && now < m_nextReconnectAt) {
      return;
    }

    const int fd = connectUnixSocket(m_socketPath);
    if (fd < 0) {
      scheduleReconnect();
      return;
    }

    std::string subscribe(kEventStreamRequest);
    subscribe.push_back('\n');
    if (!sendAll(fd, subscribe)) {
      ::close(fd);
      scheduleReconnect();
      return;
    }

    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
      (void)::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    m_eventSocketFd = fd;
    m_nextReconnectAt = {};
    m_reconnectBackoff = kReconnectInitial;
    m_readBuffer.clear();
    kLog.debug("connected to umbriel event stream");
  }

  void UmbrielRuntime::closeSocket(bool scheduleReconnectFlag) {
    if (m_eventSocketFd >= 0) {
      ::close(m_eventSocketFd);
      m_eventSocketFd = -1;
      notifyStreamReset();
    }

    if (scheduleReconnectFlag) {
      scheduleReconnect();
    } else {
      m_nextReconnectAt = {};
    }
  }

  void UmbrielRuntime::scheduleReconnect() {
    const auto now = std::chrono::steady_clock::now();
    m_nextReconnectAt = now + m_reconnectBackoff;
    const auto doubled = m_reconnectBackoff * 2;
    m_reconnectBackoff = std::min(doubled, kReconnectMax);
  }

  void UmbrielRuntime::readSocket() {
    std::array<char, 4096> buffer{};
    while (true) {
      const ssize_t readBytes = ::read(m_eventSocketFd, buffer.data(), buffer.size());
      if (readBytes > 0) {
        m_readBuffer.insert(m_readBuffer.end(), buffer.begin(), buffer.begin() + readBytes);
        if (m_readBuffer.size() > kReadBufferMaxBytes) {
          kLog.warn("umbriel event stream read buffer exceeded {} bytes; reconnecting", kReadBufferMaxBytes);
          closeSocket(true);
          m_readBuffer.clear();
          return;
        }
        continue;
      }

      if (readBytes == 0) {
        closeSocket(true);
        return;
      }

      if (errno == EINTR) {
        continue;
      }
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        break;
      }

      closeSocket(true);
      return;
    }

    parseMessages();
  }

  void UmbrielRuntime::parseMessages() {
    auto lineStart = m_readBuffer.begin();
    for (auto it = m_readBuffer.begin(); it != m_readBuffer.end(); ++it) {
      if (*it != '\n') {
        continue;
      }

      std::string line(lineStart, it);
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }

      if (!line.empty() && !handleMessage(line)) {
        m_readBuffer.clear();
        return;
      }

      lineStart = std::next(it);
    }

    if (lineStart != m_readBuffer.begin()) {
      m_readBuffer.erase(m_readBuffer.begin(), lineStart);
    }
  }

  bool UmbrielRuntime::handleMessage(std::string_view line) {
    nlohmann::json json;
    try {
      json = nlohmann::json::parse(line);
    } catch (const nlohmann::json::exception& e) {
      kLog.warn("failed to parse umbriel event stream message: {}", e.what());
      return true;
    }

    if (!json.is_object()) {
      return true;
    }

    if (json.contains("err")) {
      kLog.warn("umbriel event stream returned an error, reconnecting");
      closeSocket(true);
      return false;
    }

    const auto eventIt = json.find("event");
    if (eventIt == json.end() || !eventIt->is_string()) {
      return true;
    }

    dispatchEvent(eventIt->get_ref<const std::string&>(), json.value("data", nlohmann::json()));
    return true;
  }

  void UmbrielRuntime::ensureResolved() const {
    if (!m_resolved) {
      resolveSocketPath();
    }
  }

  void UmbrielRuntime::resolveSocketPath() const {
    m_resolved = true;
    m_socketPath = findSocketPath();
  }

} // namespace compositors::umbriel
