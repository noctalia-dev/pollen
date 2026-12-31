#pragma once

#include <string>
#include <sys/types.h>
#include <vector>

namespace greeter {
  struct Session {
    std::string id, name, icon;
    std::vector<std::string> cmd, env;
  };

  struct Account {
    std::string name;
    uid_t uid;
    std::string avatar{};
  };

  std::string publicAvatar(const std::string& name);
  std::vector<Session> sessions();
  std::vector<Account> users();
} // namespace greeter
