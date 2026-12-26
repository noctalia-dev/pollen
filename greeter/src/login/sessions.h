#pragma once

#include <string>
#include <sys/types.h>
#include <vector>

namespace greeter {
  struct Session {
    std::string id, name;
    std::vector<std::string> cmd, env;
  };

  struct Account {
    std::string name;
    uid_t uid;
  };

  std::vector<Session> sessions();
  std::vector<Account> users();
} // namespace greeter
