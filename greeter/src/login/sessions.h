#pragma once

#include <string>
#include <vector>

namespace greeter {
  struct Session {
    std::string id, name;
    std::vector<std::string> cmd, env;
  };

  std::vector<Session> sessions();
  std::vector<std::string> users();
} // namespace greeter
