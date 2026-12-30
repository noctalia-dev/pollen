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
    Evaluator(Callback callback, Callback memoryChanged);
    void preview(std::string expression, Evaluation mode, DraftRef draft);
    void cancel();
    void accept();
    void updateMemory(MemoryAction action);
    std::string decimalPoint() const { return m_engine.decimalPoint(); }

  private:
    void run(const std::stop_token& stop);

    Engine m_engine;
    Callback m_callback;
    Callback m_memoryChanged;
    std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
    std::mutex m_mutex;
    std::condition_variable_any m_work;
    struct Preview {
      std::string expression;
      Evaluation mode;
      DraftRef draft;
    };
    std::optional<Preview> m_pending;
    std::optional<MemoryAction> m_memory;
    bool m_accept = false;
    std::shared_ptr<int> m_ticket;
    std::jthread m_worker;
  };
} // namespace calc
