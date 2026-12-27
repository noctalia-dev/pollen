#pragma once

namespace greeter::manager {
  struct Identity;
  bool sendFrame(int socket, const Identity& greeter);
} // namespace greeter::manager
