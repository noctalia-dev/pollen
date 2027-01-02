#pragma once

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <poll.h>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>

namespace greeter::pam {
  inline constexpr auto kLoginSocket = "POLLEN_LOGIN_SOCKET";
  inline constexpr char kFingerprintOption[] = "--fingerprint";
  inline constexpr char kFaceOption[] = "--face";
  inline constexpr int kSocket = 3;
  // Shared by a greeter's password helpers so that only one verifies at a time.
  inline constexpr int kLock = 4;
  inline constexpr std::uint16_t kVersion = 1;
  inline constexpr std::size_t kMaxPayload = 64 * 1024;
  inline constexpr std::string_view kSuccess = "ok";
  inline constexpr std::string_view kFailure = "failed";

  enum class Kind : std::uint16_t {
    Secret = 1,
    Visible,
    Info,
    Error,
    Answer,
    Result,
    Account,
    Ready,
    Session,
    ScanInfo,
    ScanError,
    ScanStopped,
    ScanReady,
    StartFace,
    FaceInfo,
    FaceError,
    FaceStopped
  };

  // One native-order packet per message on the private SOCK_SEQPACKET pair.
  struct Header {
    std::uint16_t version;
    Kind kind;
    std::uint32_t length;
  };
  static_assert(sizeof(Header) == 8);

  // No peer may send ahead of a question or answer, including a prequeued success result.
  inline bool awaitingPeer(int fd) {
    pollfd peer{.fd = fd, .events = POLLIN};
    int ready;
    do {
      ready = ::poll(&peer, 1, 0);
    } while (ready < 0 && errno == EINTR);
    return ready == 0;
  }

  inline bool sendFrame(int fd, Kind kind, std::string_view text) {
    if (text.size() > kMaxPayload || text.contains('\0')) {
      return false;
    }
    Header header{kVersion, kind, static_cast<std::uint32_t>(text.size())};
    // Send the field's bytes directly. Do not serialize answers into an owning string.
    iovec parts[]{{&header, sizeof(header)}, {const_cast<char*>(text.data()), text.size()}};
    msghdr message{.msg_iov = parts, .msg_iovlen = 2};
    const int flags = kind == Kind::Answer ? MSG_NOSIGNAL | MSG_DONTWAIT : static_cast<int>(MSG_NOSIGNAL);
    ssize_t n;
    do {
      n = ::sendmsg(fd, &message, flags);
    } while (n < 0 && errno == EINTR);
    return n == static_cast<ssize_t>(sizeof(header) + text.size());
  }

  enum class Read { Packet, Closed, NotReady, Invalid };

  class Frame {
  public:
    Frame() = default;
    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;
    ~Frame() { ::explicit_bzero(m_data, m_used); }

    Kind kind() const { return m_header.kind; }
    std::string_view text() const { return {m_data, m_used}; }

    // The UI requires kernel credentials on each packet, not the socketpair creator's SO_PEERCRED.
    Read receive(int fd, pid_t child = 0) {
      if (m_used) {
        ::explicit_bzero(m_data, m_used);
        m_used = 0;
      }
      iovec parts[]{{&m_header, sizeof(m_header)}, {m_data, sizeof(m_data)}};
      alignas(cmsghdr) char control[CMSG_SPACE(sizeof(ucred))];
      msghdr message{.msg_iov = parts, .msg_iovlen = 2};
      if (child) {
        message.msg_control = control;
        message.msg_controllen = sizeof(control);
      }
      ssize_t n;
      do {
        n = ::recvmsg(fd, &message, child ? static_cast<int>(MSG_DONTWAIT) : 0);
      } while (n < 0 && errno == EINTR);
      if (n < 0) {
        return errno == EAGAIN ? Read::NotReady : Read::Invalid;
      }
      if (n == 0 && message.msg_controllen == 0) {
        return Read::Closed;
      }
      if (n < static_cast<ssize_t>(sizeof(m_header))) {
        return Read::Invalid;
      }
      m_used = static_cast<std::size_t>(n) - sizeof(m_header);
      if ((message.msg_flags & (MSG_TRUNC | MSG_CTRUNC))
          || m_header.version != kVersion
          || m_header.length != m_used
          || kind() < Kind::Secret
          || kind() > Kind::FaceStopped
          || text().contains('\0')) {
        return Read::Invalid;
      }
      if (child) {
        const auto* cmsg = CMSG_FIRSTHDR(&message);
        if (!cmsg
            || cmsg->cmsg_level != SOL_SOCKET
            || cmsg->cmsg_type != SCM_CREDENTIALS
            || cmsg->cmsg_len != CMSG_LEN(sizeof(ucred))) {
          return Read::Invalid;
        }
        ucred sender{};
        std::memcpy(&sender, CMSG_DATA(cmsg), sizeof(sender));
        if (sender.pid != child || sender.uid != ::getuid()) {
          return Read::Invalid;
        }
      }
      return Read::Packet;
    }

  private:
    Header m_header;
    char m_data[kMaxPayload];
    std::size_t m_used = 0;
  };
} // namespace greeter::pam
