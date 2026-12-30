#pragma once

#include "engine.h"

#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>

namespace calc {
  class Evaluator {
  public:
    using Callback = std::function<void(Result)>;
    explicit Evaluator(Callback callback);
    void preview(std::string expression);
    void cancel();
    void accept();
    std::string decimalPoint() const { return m_engine.decimalPoint(); }

  private:
    void run(const std::stop_token& stop);

    Engine m_engine;
    Callback m_callback;
    std::mutex m_mutex;
    std::condition_variable_any m_work;
    std::optional<std::string> m_pending;
    bool m_accept = false;
    std::shared_ptr<int> m_ticket;
    std::jthread m_worker;
  };
} // namespace calc
