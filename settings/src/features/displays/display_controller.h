#pragma once

#include "app/notice.h"
#include "backends/umbriel/store.h"
#include "core/timer_manager.h"
#include "model/model.h"

#include <chrono>
#include <functional>
#include <string>
#include <string_view>

class Box;
class Flex;
class Label;

namespace pollen {
  struct DisplayHost {
    Model& model;
    umbriel::Store& umbriel;
    std::function<bool()> canPreview;
    std::function<void()> invalidateRefresh;
    std::function<void()> openPreviewModal;
    std::function<void()> closeModal;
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
    void addConfirmation(Box& dialog);
    Flex& addDisplays(Flex& content, float width);
    void preview();
    void keep();
    void revert(bool timeout = false);

    void clearCountdown() { m_countdown = nullptr; }

  private:
    void addMap(Flex& content, float width, const std::vector<DisplayRect>& layout, bool editable);
    void finishPreview(std::string_view messageKey, Notice kind);

    DisplayHost m_host;
    Label* m_countdown = nullptr;
    int m_seconds = 0;
    std::chrono::steady_clock::time_point m_deadline;
    Timer m_timer;
  };
} // namespace pollen
