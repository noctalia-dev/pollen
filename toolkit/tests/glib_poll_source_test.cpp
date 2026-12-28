#include "core/glib_poll_source.h"
#include "test_check.h"

#include <memory>
#include <thread>

namespace {
  struct Callback {
    GMainContext* expected;
    bool ran = false;
  };

  // A source attached by a worker after the fds were collected must still wake the poll.
  void workerSourceWakesPoll(GMainContext* context) {
    GlibPollSource source(context);
    TEST_CHECK(g_main_context_get_thread_default() == nullptr);
    Callback callback{.expected = context};

    std::vector<pollfd> fds;
    auto start = source.addPollFds(fds);
    std::thread([&] {
      GSource* idle = g_idle_source_new();
      g_source_set_callback(
          idle,
          [](gpointer data) -> gboolean {
            auto& result = *static_cast<Callback*>(data);
            GMainContext* current = g_main_context_ref_thread_default();
            TEST_CHECK(current == result.expected);
            g_main_context_unref(current);
            result.ran = true;
            return G_SOURCE_REMOVE;
          },
          &callback, nullptr
      );
      g_source_attach(idle, context);
      g_source_unref(idle);
    }).join();
    TEST_CHECK(::poll(fds.data(), fds.size(), 1000) > 0);
    source.dispatch(fds, start);

    if (!callback.ran) {
      fds.clear();
      start = source.addPollFds(fds);
      TEST_CHECK(source.pollTimeoutMs() == 0);
      TEST_CHECK(::poll(fds.data(), fds.size(), 0) >= 0);
      source.dispatch(fds, start);
    }
    TEST_CHECK(callback.ran);
    TEST_CHECK(g_main_context_get_thread_default() == nullptr);
  }
} // namespace

int main() {
  workerSourceWakesPoll(g_main_context_default());
  const std::unique_ptr<GMainContext, decltype(&g_main_context_unref)> context(
      g_main_context_new(), g_main_context_unref
  );
  workerSourceWakesPoll(context.get());
}
