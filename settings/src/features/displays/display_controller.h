#pragma once

#include "app/notice.h"
#include "backends/umbriel/store.h"
#include "core/timer_manager.h"
#include "dialogs/dialogs.h"
#include "model/model.h"
#include "platform/service_job.h"

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

class Button;
class Flex;
class Label;
class ScrollView;

namespace pollen {
  struct DisplayHost {
    Model& model;
    Dialogs& dialogs;
    umbriel::Store& umbriel;
    std::function<bool()> canPreview;
    std::function<void()> invalidateRefresh;
    std::function<void(const std::string&, Notice)> feedback;
    std::function<void()> rebuildBody;
    std::function<void()> requestLayout;
    std::function<bool()> shiftHeld;
  };

  class DisplayController {
  public:
    explicit DisplayController(DisplayHost host);
    ~DisplayController();

    void addActions(Flex& content, float width);
    Flex& addDisplays(Flex& content, float width, std::unique_ptr<Button> reset);

  private:
    void preview();
    void keep();
    void revert(bool timeout = false);
    void addConfirmation(ScrollView& body, Flex& actions, const umbriel::DisplayFeedback& issues);
    void addMap(Flex& content, float width, const std::vector<DisplayRect>& layout, bool editable);
    void finishPreview(std::string_view messageKey, Notice kind);

    DisplayHost m_host;
    ServiceJob m_loginSync;
    Label* m_countdown = nullptr;
    int m_seconds = 0;
    std::chrono::steady_clock::time_point m_deadline;
    Timer m_timer;
  };
} // namespace pollen
