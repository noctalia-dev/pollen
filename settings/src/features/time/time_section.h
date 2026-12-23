#pragma once

#include "app/notice.h"
#include "features/time/timedate.h"

#include <functional>
#include <memory>
#include <thread>

class Flex;

namespace pollen {
  struct TimeHost {
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> requestBody;
    std::function<void()> chooseZone;
    std::function<void(timedate::SetTime)> editTime;
    std::function<void()> closeEditor;
  };

  class TimeSection {
  public:
    explicit TimeSection(TimeHost host);
    ~TimeSection();
    void addControls(Flex& content);
    void refresh();
    const std::vector<std::string>& zones() const { return m_zones; }
    void chooseZone(const std::string& zone);
    void buildEditor(Flex& content, timedate::SetTime& draft);
    void buildFooter(Flex& footer, const timedate::SetTime& draft);

  private:
    void start(timedate::Request request);
    void finish(std::expected<timedate::Snapshot, timedate::Error> reply);
    void cancel();

    TimeHost m_host;
    std::variant<std::monostate, timedate::State, timedate::Error> m_state;
    std::vector<std::string> m_zones;
    std::string m_clock;
    bool m_dirty = false;
    bool m_saving = false;
    std::shared_ptr<GCancellable> m_cancel;
    std::jthread m_worker;
  };
} // namespace pollen
