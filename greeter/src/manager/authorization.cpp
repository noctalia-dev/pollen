#include "manager/authorization.h"

#include "auth/pam_protocol.h"

#include <chrono>

namespace greeter::manager {
  namespace {
    bool authenticated(const pollfd& channel) {
      Control result{};
      return channel.revents == POLLIN
          && ::recv(channel.fd, &result, sizeof(result), MSG_TRUNC | MSG_DONTWAIT) == sizeof(result)
          && result == Control::Authenticated;
    }
  } // namespace

  std::optional<Method> awaitAuthentication(int interactive, int fingerprint, int client, int watch, int screen) {
    using namespace std::chrono;
    const auto deadline = steady_clock::now() + seconds(120);
    pollfd events[]{
        {interactive, POLLIN, 0}, {fingerprint, POLLIN, 0}, {watch, POLLPRI, 0}, {screen, POLLIN, 0}, {client, 0, 0}
    };
    for (;;) {
      const auto remaining = ceil<milliseconds>(deadline - steady_clock::now()).count();
      if (remaining <= 0
          || ::poll(events, 5, static_cast<int>(remaining)) <= 0
          || events[2].revents
          || events[3].revents
          || events[4].revents) {
        return {};
      }
      // A tie goes to the interactive transaction so PAM can use its password for session setup.
      if (authenticated(events[0])) {
        return Method::Interactive;
      }
      if (authenticated(events[1])) {
        return Method::Fingerprint;
      }
      if (events[0].revents) {
        return {};
      }
      if (events[1].revents) {
        events[1].fd = -1;
        if (!pam::sendFrame(client, pam::Kind::ScanStopped, {})) {
          return {};
        }
      }
    }
  }
} // namespace greeter::manager
