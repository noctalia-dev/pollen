#pragma once

#include "app/page_host.h"
#include "core/timer_manager.h"
#include "pollen-desktop-ipc/bluetooth.h"

#include <chrono>
#include <optional>

class Flex;

namespace pollen {
  class SettingControls;

  class BluetoothPage {
  public:
    BluetoothPage(PageHost page, SettingControls& controls);
    bool addPreferences(Flex& summary);
    void addPaired(Flex& body);
    void refresh();

  private:
    using Status = desktop::ipc::bluetooth::Status;
    using Request = desktop::ipc::bluetooth::Request;
    using Device = desktop::ipc::bluetooth::Device;
    void send(Request request);
    void addAdapter(Flex& group, const Status& status);
    void addDevice(Flex& group, const Device& device);
    void edit(Request request, const std::string& label);

    PageHost m_page;
    SettingControls& m_controls;
    std::optional<Status> m_status;
    std::optional<Request> m_pending;
    std::chrono::steady_clock::time_point m_deadline;
    Timer m_check;
    std::string m_expanded;
  };
} // namespace pollen
