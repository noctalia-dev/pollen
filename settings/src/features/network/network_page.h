#pragma once

#include "app/notice.h"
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
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> showEditor;
    std::function<void()> closeEditor;
    std::function<void()> requestBody;
  };

  class NetworkPage {
  public:
    explicit NetworkPage(NetworkHost host);
    void addList(Flex& content);
    void refresh();
    bool pending() const { return m_pending.has_value() || m_radio.has_value(); }
    std::string editorTitle() const;
    std::string_view editorIcon() const;
    void buildEditor(Flex& content);
    void buildFooter(Flex& footer);
    void discard();

  private:
    using Clock = std::chrono::steady_clock;
    using Status = desktop::ipc::network::Status;
    struct Radio {
      bool target;
      Clock::time_point deadline;
    };
    struct Pending {
      std::string token;
      Clock::time_point deadline;
    };
    static std::expected<Status, std::string> snapshot();
    void addConnection(Flex& content, const Status& status);
    void addIp(Flex& content, bool ipv6);
    void updateSave();
    void submit();
    bool command(std::string_view name);

    NetworkHost m_host;
    std::expected<Status, std::string> m_status;
    std::optional<desktop::ipc::network::Edit> m_draft;
    std::optional<Radio> m_radio;
    std::optional<Pending> m_pending;
    Button* m_save = nullptr;
  };
} // namespace pollen
