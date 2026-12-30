#include "evaluator.h"

#include "core/deferred_call.h"

#include <utility>

namespace calc {
  Evaluator::Evaluator(Callback callback, Callback memoryChanged)
      : m_callback(std::move(callback)), m_memoryChanged(std::move(memoryChanged)),
        m_worker([this](const std::stop_token& stop) { run(stop); }) {}

  void Evaluator::preview(std::string expression, Evaluation mode, DraftRef draft) {
    std::scoped_lock lock(m_mutex);
    m_ticket = std::make_shared<int>(0);
    m_pending = Preview{std::move(expression), mode, std::move(draft)};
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

  void Evaluator::updateMemory(MemoryAction action) {
    std::scoped_lock lock(m_mutex);
    m_memory = action;
    m_work.notify_one();
  }

  void Evaluator::run(const std::stop_token& stop) {
    while (!stop.stop_requested()) {
      std::unique_lock lock(m_mutex);
      if (!m_work.wait(lock, stop, [this] { return m_pending || m_accept || m_memory; })) {
        return;
      }
      // An accepted preview must become Ans before evaluating the next edit.
      if (std::exchange(m_accept, false)) {
        m_engine.accept();
      }
      // Memory applies to the displayed value even if another edit is already queued.
      if (auto action = std::exchange(m_memory, std::nullopt)) {
        lock.unlock();
        auto result = m_engine.updateMemory(*action);
        DeferredCall::callLater([alive = std::weak_ptr(m_lifetime), notify = m_memoryChanged,
                                 result = std::move(result)] mutable {
          if (!alive.expired()) {
            notify(std::move(result));
          }
        });
        continue;
      }
      if (!m_pending) {
        continue;
      }
      const auto request = std::exchange(m_pending, std::nullopt);
      const std::weak_ptr<int> ticket = m_ticket;
      lock.unlock();
      auto result = m_engine.evaluate(request->expression, request->mode, request->draft);
      DeferredCall::callLater([ticket, notify = m_callback, result = std::move(result)] mutable {
        if (!ticket.expired()) {
          notify(std::move(result));
        }
      });
    }
  }
} // namespace calc
