#pragma once

#include "ipc/ipc_service.h"

class CalendarService;
class ConfigService;

namespace calendar {
  class AccountManager {
  public:
    AccountManager(ConfigService& config, CalendarService& service);
    void registerIpc(IpcService& ipc);

  private:
    nlohmann::json snapshot() const;
    IpcService::Result mutate(const nlohmann::json& request, bool remove);

    ConfigService& m_config;
    CalendarService& m_service;
    std::string m_revision;
    nlohmann::json m_operation;
  };
} // namespace calendar
