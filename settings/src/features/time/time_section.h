#pragma once

#include "app/notice.h"
#include "dialogs/dialogs.h"
#include "features/time/timedate.h"
#include "platform/service_job.h"

#include <functional>

class Flex;

namespace pollen {
  struct TimeHost {
    Dialogs& dialogs;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> requestBody;
  };

  class TimeSection {
  public:
    explicit TimeSection(TimeHost host);
    void addControls(Flex& content);
    void refresh();

  private:
    Dialog zoneDialog();
    Dialog timeDialog(timedate::SetTime& draft);
    void chooseZone(const std::string& zone);
    void apply(const timedate::SetTime& draft);
    void start(timedate::Request request);
    void finish(std::expected<timedate::Snapshot, timedate::Error> reply);

    TimeHost m_host;
    std::variant<std::monostate, timedate::State, timedate::Error> m_state;
    std::vector<std::string> m_zones;
    std::string m_clock;
    bool m_dirty = false;
    bool m_saving = false;
    ServiceJob m_job;
  };
} // namespace pollen
