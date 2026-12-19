#include "ipc/ipc_client.h"

#include "pollen-desktop-ipc/client.h"

#include <chrono>
#include <filesystem>
#include <print>
#include <string>

int IpcClient::send(const std::string& command) {
  const std::string path = pollen::desktop::ipc::socketPath();
  if (path.empty()) {
    std::println(stderr, "error: XDG_RUNTIME_DIR is not set");
    return 1;
  }

  std::string cwd;
  std::error_code ec;
  const std::filesystem::path current = std::filesystem::current_path(ec);
  if (!ec && current.is_absolute()) {
    cwd = current.string();
  }

  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  auto reply = pollen::desktop::ipc::action(path, command, cwd, deadline);
  if (!reply) {
    std::println(stderr, "error: {}", reply.error());
    return 1;
  }

  if (reply->contains("output") && (*reply)["output"].is_string()) {
    const auto& out = (*reply)["output"].get_ref<const std::string&>();
    std::print("{}", out);
    return out.starts_with("error") ? 1 : 0;
  }
  return 0;
}
