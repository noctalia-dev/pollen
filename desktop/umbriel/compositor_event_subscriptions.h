#pragma once

#include "core/poll_source.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace compositors {

  // Event-stream connections requested by plugin scripts through platform.compositor.subscribe(). Each subscription
  // owns its own nonblocking socket to Umbriel, separate from UmbrielRuntime's stream, sends the subscribe request,
  // and forwards every message untouched. Nothing is cached or replayed: Umbriel's own initial snapshot after each
  // handshake is what a subscriber sees first.
  //
  // When a connection drops (EOF, read error, oversized line, or an `err` reply) the subscriber receives
  // ("reset", nullptr) and the subscription reconnects with exponential backoff. When the subscriber refuses a
  // message (its script event queue is full), the stream is desynced: the socket closes at once, buffered lines are
  // dropped, and the next connect attempt delivers ("reset", nullptr) before handshaking again, so the subscriber
  // never continues from a stream with a hole in it. Main thread only: subscriptions arrive as script side effects
  // and are released when their Luau host dies.
  class CompositorEventSubscriptions final : public PollSource {
  public:
    // The message's `data`, or the "error" message text; null for the "reset" event.
    using Payload = std::shared_ptr<const nlohmann::json>;
    // Returns false when the subscriber could not accept the message.
    using Delivery = std::function<bool(std::string_view event, Payload data)>;

    CompositorEventSubscriptions() = default;
    ~CompositorEventSubscriptions() override;

    CompositorEventSubscriptions(const CompositorEventSubscriptions&) = delete;
    CompositorEventSubscriptions& operator=(const CompositorEventSubscriptions&) = delete;

    // `events` names the Umbriel event families to stream.
    void subscribe(std::uint64_t hostId, int subscriptionId, std::vector<std::string> events, Delivery delivery);
    void unsubscribe(std::uint64_t hostId, int subscriptionId);
    void release(std::uint64_t hostId);

    int pollTimeoutMs() const override;
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  protected:
    void doAddPollFds(std::vector<pollfd>& fds) override;

  private:
    using Clock = std::chrono::steady_clock;

    struct Subscription {
      std::uint64_t serial = 0;
      std::uint64_t hostId = 0;
      int subscriptionId = 0;
      std::vector<std::string> events;
      Delivery delivery;
      int fd = -1;
      // Set once the current connection delivered a message; a proven stream resets the backoff.
      bool delivered = false;
      // A "reset" the subscriber has not accepted yet; delivered before the next handshake.
      bool resetPending = false;
      std::vector<char> readBuffer;
      Clock::time_point nextConnectAt;
      std::chrono::seconds backoff{1};
    };

    [[nodiscard]] Subscription* find(std::uint64_t serial) const;
    // Delivers a pending "reset" first; while the subscriber refuses it, retries later without connecting.
    static void connect(Subscription& subscription);
    // Closes the connection, delivers ("reset", nullptr) when it was open, and schedules the reconnect.
    static void disconnect(Subscription& subscription);
    // The subscriber refused a stream message: closes the connection and resubscribes after the initial backoff.
    static void desync(Subscription& subscription);
    static void closeSocket(Subscription& subscription);
    static void scheduleReconnect(Subscription& subscription);
    static void readSocket(Subscription& subscription);
    // Handles every complete buffered line. Returns false when a line ended the connection.
    [[nodiscard]] static bool handleLines(Subscription& subscription);
    [[nodiscard]] static bool handleLine(Subscription& subscription, std::string_view line);
    // Returns false when the subscriber refused the message; the caller must desync.
    [[nodiscard]] static bool deliverMessage(Subscription& subscription, std::string_view event, Payload data);

    std::vector<std::unique_ptr<Subscription>> m_subscriptions;
    // Serials of the subscriptions whose fds the last doAddPollFds() appended, in order. dispatch() matches them by
    // serial and fd, so a subscription added or removed between poll and dispatch is never misattributed.
    std::vector<std::uint64_t> m_polledSerials;
    std::uint64_t m_nextSerial = 1;
  };

} // namespace compositors
