#pragma once

#include <string_view>
#include <sys/types.h>

namespace process::app_scope {
  bool inDesktopService(std::string_view cgroup, unsigned int uid);
  bool inDesktopService();
  [[nodiscard]] bool start(pid_t pid);
} // namespace process::app_scope
