#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <thread>

using GDBusConnection = struct _GDBusConnection;
using GMainContext = struct _GMainContext;

namespace pollen {
  // Owns the application id on the session bus (org.freedesktop.Application), so a later launch
  // hands its page and activation token to the running window instead of opening another one.
  class SingleInstance {
  public:
    SingleInstance() = default;
    ~SingleInstance();
    SingleInstance(const SingleInstance&) = delete;
    SingleInstance& operator=(const SingleInstance&) = delete;

    // False when another instance owns `appId`; `page` and `token` were forwarded to it.
    // Without a session bus every launch runs standalone.
    bool claim(const std::string& appId, const std::string& page, const std::string& token);

    // Runs on the main loop for each later launch; `page` is empty for a plain activation.
    std::function<void(const std::string& page, const std::string& token)> onActivate;

  private:
    GDBusConnection* m_bus = nullptr;
    GMainContext* m_context = nullptr;
    unsigned m_registration = 0;
    std::atomic<bool> m_stop = false;
    std::thread m_thread;
  };
} // namespace pollen
