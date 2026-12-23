#include "scripting/runtime/script_health.h"
#include "scripting/runtime/script_mailbox.h"
#include "test_check.h"

#include <chrono>
#include <string>
#include <utility>

namespace {
  using namespace scripting;
  using namespace std::chrono_literals;
  using Post = ScriptMailbox::Post;

  const ScriptMailbox::TimePoint kStart{1h};

  CallEvent call(std::string name, std::optional<std::string> key = std::nullopt, bool droppable = false) {
    return {
        .functionName = std::move(name),
        .args = {},
        .snapshot = {},
        .coalesceKey = std::move(key),
        .droppable = droppable
    };
  }

  std::string takeCall(ScriptMailbox& mailbox) {
    const auto event = mailbox.take();
    const auto* taken = event.has_value() ? std::get_if<CallEvent>(&event->payload) : nullptr;
    return taken != nullptr ? taken->functionName : std::string();
  }

  void fill(ScriptMailbox& mailbox, int count) {
    for (int i = 0; i < count; ++i) {
      TEST_CHECK(mailbox.post(call("c" + std::to_string(i)), kStart) != Post::Refused);
    }
  }

  void coalescing() {
    ScriptMailbox mailbox;
    TEST_CHECK(mailbox.post(call("move", "pointer"), kStart) == Post::AcceptedNeedsDrain);
    TEST_CHECK(mailbox.post(call("click"), kStart) == Post::Accepted);
    // The newest state takes the place of the oldest one of its stream, across callbacks.
    TEST_CHECK(mailbox.post(call("leave", "pointer"), kStart) == Post::Accepted);
    TEST_CHECK(takeCall(mailbox) == "leave");
    TEST_CHECK(takeCall(mailbox) == "click");
    // The drain task ends with the queue, so the next event needs a new one.
    TEST_CHECK(!mailbox.take().has_value());
    TEST_CHECK(mailbox.post(call("click"), kStart) == Post::AcceptedNeedsDrain);
  }

  void updateRate() {
    ScriptMailbox mailbox;
    mailbox.setUpdateInterval(100ms);
    (void)mailbox.post(UpdateEvent{}, kStart);
    (void)mailbox.post(UpdateEvent{}, kStart + 1s);
    TEST_CHECK(mailbox.take().has_value());
    (void)mailbox.post(UpdateEvent{}, kStart + 2s);
    TEST_CHECK(!mailbox.take().has_value()); // one queued, then one running
    mailbox.updateFinished();
    (void)mailbox.post(UpdateEvent{}, kStart + 90ms);
    TEST_CHECK(!mailbox.take().has_value());
    (void)mailbox.post(UpdateEvent{}, kStart + 95ms); // timers may fire slightly early
    TEST_CHECK(mailbox.take().has_value());
  }

  void bound() {
    ScriptMailbox mailbox;
    TEST_CHECK(mailbox.post(call("hover", std::nullopt, true), kStart) == Post::AcceptedNeedsDrain);
    fill(mailbox, 63);
    TEST_CHECK(mailbox.post(call("hover", std::nullopt, true), kStart) == Post::Refused);
    TEST_CHECK(mailbox.post(UpdateEvent{}, kStart) == Post::Refused);
    TEST_CHECK(mailbox.post(call("evicts the hover"), kStart) == Post::Accepted);
    TEST_CHECK(mailbox.post(call("nothing left to evict"), kStart) == Post::Refused);
    TEST_CHECK(mailbox.post(SoundLoadResultEvent{}, kStart) == Post::Accepted);
    TEST_CHECK(mailbox.post(StreamExitEvent{}, kStart) == Post::Accepted);
    TEST_CHECK(takeCall(mailbox) == "c0");
  }

  void reloadAndStop() {
    ScriptMailbox mailbox;
    fill(mailbox, 64); // a reload gets through a full queue
    TEST_CHECK(mailbox.post(ReloadEvent{}, kStart) == Post::Accepted);
    TEST_CHECK(mailbox.generation() == 1);
    const auto reload = mailbox.take();
    TEST_CHECK(reload.has_value() && std::holds_alternative<ReloadEvent>(reload->payload) && reload->generation == 1);

    fill(mailbox, 3);
    TEST_CHECK(mailbox.postStop({.signal = 15}) == Post::Accepted);
    TEST_CHECK(mailbox.post(call("late"), kStart) == Post::Refused);
    TEST_CHECK(!mailbox.closed());
    const auto stop = mailbox.take();
    TEST_CHECK(stop.has_value() && std::get<StopEvent>(stop->payload).signal == 15);
    mailbox.close();
    TEST_CHECK(mailbox.closed() && !mailbox.take().has_value());
  }

  void health() {
    using Failure = ScriptHealth::Failure;
    ScriptHealth health;
    TEST_CHECK(!health.record(false, true, kStart) && !health.record(false, true, kStart));
    TEST_CHECK(!health.record(true, false, kStart)); // breaks the run of timeouts
    TEST_CHECK(!health.record(false, true, kStart) && !health.record(false, true, kStart));
    TEST_CHECK(health.record(false, true, kStart) == Failure::Timeouts);
    TEST_CHECK(health.unhealthy() && !health.record(false, true, kStart)); // reported once

    health.reset();
    for (int i = 0; i < 4; ++i) {
      TEST_CHECK(!health.record(false, false, kStart));
    }
    // Old errors leave the window, so it takes four more.
    TEST_CHECK(!health.record(false, false, kStart + 61s));
    for (int i = 0; i < 3; ++i) {
      TEST_CHECK(!health.record(false, false, kStart + 61s));
    }
    TEST_CHECK(health.record(false, false, kStart + 61s) == Failure::Errors);
  }
} // namespace

int main() {
  coalescing();
  updateRate();
  bound();
  reloadAndStop();
  health();
  return 0;
}
