#pragma once

#include "core/poll_source.h"
#include "umbriel-ipc/event_connection.h"

#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace scripting {

  // Main thread only. Each plugin subscription gets its own connection so queue overflow and
  // resubscription never interrupt another subscriber or the desktop's stream.
  class UmbrielSubscriptions final : public PollSource {
  public:
    using Payload = std::shared_ptr<const nlohmann::json>;
    using Delivery = std::function<bool(std::string_view event, Payload data)>;

    void subscribe(std::uint64_t hostId, int subscriptionId, const std::vector<std::string>& events, Delivery delivery);
    void unsubscribe(std::uint64_t hostId, int subscriptionId);
    void release(std::uint64_t hostId);

    int pollTimeoutMs() const override;
    void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;

  private:
    void doAddPollFds(std::vector<pollfd>& fds) override;

    struct Subscription {
      std::uint64_t hostId;
      int subscriptionId;
      pollen::umbriel::ipc::EventConnection connection;
      // A replacement between poll and dispatch must not inherit the old fd's readiness.
      std::optional<std::size_t> pollIndex;

      Subscription(std::uint64_t host, int id, const std::vector<std::string>& events, Delivery delivery);
    };

    std::list<Subscription> m_subscriptions;
  };

} // namespace scripting
