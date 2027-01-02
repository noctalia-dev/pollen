#include "manager/authorization.h"

#include "auth/pam_protocol.h"

#include <chrono>
#include <utility>

namespace greeter::manager {
  namespace {
    std::optional<Control> receive(const pollfd& channel) {
      Control result{};
      if (channel.revents != POLLIN
          || ::recv(channel.fd, &result, sizeof(result), MSG_TRUNC | MSG_DONTWAIT) != sizeof(result)) {
        return {};
      }
      return result;
    }
  } // namespace

  std::optional<Method> awaitAuthentication(
      int interactive, int fingerprint, int client, int watch, int screen, std::function<int()> startFace
  ) {
    using namespace std::chrono;
    const auto deadline = steady_clock::now() + seconds(120);
    pollfd events[]{{interactive, POLLIN, 0}, {fingerprint, POLLIN, 0}, {-1, POLLIN, 0},
                    {watch, POLLPRI, 0},      {screen, POLLIN, 0},      {client, 0, 0}};
    auto& [primary, reader, camera, terminal, greeter, connection] = events;
    const auto retire = [client](pollfd& scan, pam::Kind stopped) {
      if (!scan.revents) {
        return true;
      }
      scan.fd = -1;
      return pam::sendFrame(client, stopped, {});
    };
    for (;;) {
      const auto remaining = ceil<milliseconds>(deadline - steady_clock::now()).count();
      if (remaining <= 0
          || ::poll(events, std::size(events), static_cast<int>(remaining)) <= 0
          || terminal.revents
          || greeter.revents
          || connection.revents) {
        return {};
      }
      // A tie goes to the interactive transaction so PAM can use its password for session setup.
      const auto result = receive(primary);
      if (result == Control::Authenticated) {
        return Method::Interactive;
      }
      if (receive(reader) == Control::Authenticated) {
        return Method::Fingerprint;
      }
      if (receive(camera) == Control::Authenticated) {
        return Method::Face;
      }
      if (primary.revents) {
        if (result != Control::StartFace || !startFace) {
          return {};
        }
        auto start = std::exchange(startFace, {});
        camera.fd = start();
        if (camera.fd < 0 && !pam::sendFrame(client, pam::Kind::FaceStopped, {})) {
          return {};
        }
      }
      if (!retire(reader, pam::Kind::ScanStopped) || !retire(camera, pam::Kind::FaceStopped)) {
        return {};
      }
    }
  }
} // namespace greeter::manager
