#include "scripting/umbriel_subscriptions.h"

#include <nlohmann/json.hpp>
#include <utility>

namespace scripting {

  UmbrielSubscriptions::Subscription::Subscription(
      std::uint64_t host, int id, const std::vector<std::string>& events, Delivery delivery
  )
      : hostId(host), subscriptionId(id),
        connection(events, [delivery = std::move(delivery)](std::string_view event, nlohmann::json&& data) {
          return delivery(event, event == "reset" ? nullptr : std::make_shared<const nlohmann::json>(std::move(data)));
        }) {}

  void UmbrielSubscriptions::subscribe(
      std::uint64_t hostId, int subscriptionId, const std::vector<std::string>& events, Delivery delivery
  ) {
    unsubscribe(hostId, subscriptionId);
    if (delivery) {
      m_subscriptions.emplace_back(hostId, subscriptionId, events, std::move(delivery));
    }
  }

  void UmbrielSubscriptions::unsubscribe(std::uint64_t hostId, int subscriptionId) {
    m_subscriptions.remove_if([hostId, subscriptionId](const Subscription& subscription) {
      return subscription.hostId == hostId && subscription.subscriptionId == subscriptionId;
    });
  }

  void UmbrielSubscriptions::release(std::uint64_t hostId) {
    m_subscriptions.remove_if([hostId](const Subscription& subscription) { return subscription.hostId == hostId; });
  }

  int UmbrielSubscriptions::pollTimeoutMs() const {
    int timeout = -1;
    for (const auto& subscription : m_subscriptions) {
      const int next = subscription.connection.pollTimeoutMs();
      if (next >= 0 && (timeout < 0 || next < timeout)) {
        timeout = next;
      }
    }
    return timeout;
  }

  void UmbrielSubscriptions::doAddPollFds(std::vector<pollfd>& fds) {
    for (auto& subscription : m_subscriptions) {
      subscription.pollIndex.reset();
      if (const int fd = subscription.connection.fd(); fd >= 0) {
        subscription.pollIndex = fds.size();
        fds.push_back({.fd = fd, .events = POLLIN, .revents = 0});
      }
    }
  }

  void UmbrielSubscriptions::dispatch(const std::vector<pollfd>& fds, std::size_t /*startIdx*/) {
    for (auto& subscription : m_subscriptions) {
      const auto index = subscription.pollIndex;
      subscription.connection.dispatch(index ? fds[*index].revents : 0);
    }
  }

} // namespace scripting
