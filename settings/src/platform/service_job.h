#pragma once

#include "core/deferred_call.h"

#include <gio/gio.h>
#include <memory>
#include <thread>

namespace pollen {
  // Run a blocking system service call off the UI thread. Replacing a read also
  // invalidates its reply if that reply is already waiting in the UI queue.
  class ServiceJob {
  public:
    ~ServiceJob() { cancel(); }
    bool pending() const { return m_cancel != nullptr; }

    template <typename Work, typename Finish> void start(Work work, Finish finish) {
      cancel();
      m_cancel.reset(g_cancellable_new(), g_object_unref);
      m_worker = std::jthread([this, work = std::move(work), finish = std::move(finish), cancel = m_cancel.get(),
                               token = std::weak_ptr(m_cancel)] mutable {
        auto result = work(cancel);
        DeferredCall::callLater([this, token, result = std::move(result), finish = std::move(finish)] mutable {
          if (!token.expired()) {
            m_cancel.reset();
            finish(std::move(result));
          }
        });
      });
    }

  private:
    void cancel() {
      if (m_cancel) {
        g_cancellable_cancel(m_cancel.get());
        m_worker.join();
        m_cancel.reset();
      }
    }

    std::shared_ptr<GCancellable> m_cancel;
    std::jthread m_worker;
  };
} // namespace pollen
