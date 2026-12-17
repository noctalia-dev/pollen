#pragma once

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace pollen {
  inline constexpr auto settingsAppId = "dev.noctalia.Pollen.Settings";
  enum class Notice { Info, Success, Warning, Error };

  class Notifications {
  public:
    void send(Notice kind, std::string title, std::string message, std::function<void()> fallback);
    void clearFallback() { m_fallback.reset(); }

  private:
    struct Request {
      Notice kind;
      std::string title, message;
      std::weak_ptr<std::function<void()>> fallback;
    };
    void deliver(const std::stop_token& stop);

    std::shared_ptr<std::function<void()>> m_fallback;
    std::mutex m_mutex;
    std::condition_variable_any m_ready;
    std::optional<Request> m_pending;
    std::jthread m_worker;
  };
} // namespace pollen
