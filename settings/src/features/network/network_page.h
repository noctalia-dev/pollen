#pragma once

#include "app/notice.h"
#include "dialogs/dialogs.h"
#include "platform/service_state.h"
#include "pollen-desktop-ipc/network.h"

#include <chrono>
#include <expected>
#include <functional>
#include <optional>
#include <string>

class Button;
class Flex;

namespace pollen {
  struct NetworkHost {
    Dialogs& dialogs;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> requestBody;
  };

  class NetworkPage {
  public:
    explicit NetworkPage(NetworkHost host);
    void addList(Flex& content);
    void refresh() { m_state.refresh(); }
    bool pending() const { return m_pending.has_value(); }

  private:
    using Clock = std::chrono::steady_clock;
    using Status = std::expected<desktop::ipc::network::Status, std::string>;
    struct Pending {
      std::string token;
      Clock::time_point lastReply = Clock::now();
    };
    void show();
    void showEditor();
    void buildEditor(Flex& content);
    void buildFooter(Flex& footer);
    void addIp(Flex& content, bool ipv6);
    void updateSave();
    void submit();

    NetworkHost m_host;
    ServiceState<Status> m_state;
    std::optional<Status> m_shown;
    std::optional<desktop::ipc::network::Edit> m_draft;
    std::optional<Pending> m_pending;
    Button* m_save = nullptr;
  };
} // namespace pollen
