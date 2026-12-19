#pragma once

#include <expected>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>

namespace pollen::desktop {

  class OverrideStore;

  class DesktopIpcServer {
  public:
    using ListProvider = std::function<std::expected<nlohmann::json, std::string>()>;

    DesktopIpcServer(
        std::string socketPath, OverrideStore& store, ListProvider palettes = {}, ListProvider templates = {}
    );
    ~DesktopIpcServer();

    DesktopIpcServer(const DesktopIpcServer&) = delete;
    DesktopIpcServer& operator=(const DesktopIpcServer&) = delete;

    std::expected<void, std::string> start();
    void stop();
    int fd() const { return m_fd; }
    const std::string& socketPath() const { return m_socketPath; }

    // Accepts and handles one pending connection if readable; returns false when none is waiting.
    bool acceptOnce();
    nlohmann::json dispatch(const nlohmann::json& request);

  private:
    std::string m_socketPath;
    OverrideStore& m_store;
    ListProvider m_palettes;
    ListProvider m_templates;
    int m_fd = -1;
  };

} // namespace pollen::desktop
