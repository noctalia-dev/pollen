#pragma once

#include "pollen-desktop-ipc/client.h"

#include <filesystem>
#include <functional>
#include <string>

class ConfigService;
class IpcService;
namespace pollen::desktop {
  class DesktopIpcServer;
}

namespace ipc_test {
  void writeFile(const std::filesystem::path& path, const std::string& content);
  std::string readFile(const std::filesystem::path& path);
  pollen::desktop::ipc::Deadline soon();

  void runWithCalendarAccounts(
      ConfigService& config, IpcService& commands, pollen::desktop::DesktopIpcServer& server,
      const std::filesystem::path& root, const std::function<void()>& checkClients
  );
} // namespace ipc_test
