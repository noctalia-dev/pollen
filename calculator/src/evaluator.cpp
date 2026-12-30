#include "evaluator.h"

#include "core/deferred_call.h"

#include <utility>

namespace calc {
  Evaluator::Evaluator(Callback callback)
      : m_callback(std::move(callback)), m_worker([this](const std::stop_token& stop) { run(stop); }) {}

  void Evaluator::preview(std::string expression) {
    std::scoped_lock lock(m_mutex);
    m_ticket = std::make_shared<int>(0);
    m_pending = std::move(expression);
    m_work.notify_one();
  }

  void Evaluator::cancel() {
    std::scoped_lock lock(m_mutex);
    m_ticket.reset();
    m_pending.reset();
  }

  void Evaluator::accept() {
    std::scoped_lock lock(m_mutex);
    m_accept = true;
    m_work.notify_one();
  }

  void Evaluator::run(const std::stop_token& stop) {
    while (!stop.stop_requested()) {
      std::unique_lock lock(m_mutex);
      if (!m_work.wait(lock, stop, [this] { return m_pending || m_accept; })) {
        return;
      }
      // An accepted preview must become Ans before evaluating the next edit.
      if (std::exchange(m_accept, false)) {
        m_engine.accept();
      }
      if (!m_pending) {
        continue;
      }
      const auto expression = std::exchange(m_pending, std::nullopt);
      const std::weak_ptr<int> ticket = m_ticket;
      lock.unlock();
      auto result = m_engine.evaluate(*expression);
      DeferredCall::callLater([ticket, notify = m_callback, result = std::move(result)] mutable {
        if (!ticket.expired()) {
          notify(std::move(result));
        }
      });
    }
  }
} // namespace calc
