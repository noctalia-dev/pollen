#pragma once

#include "shell/bar/widget.h"

#include <chrono>

class Button;
class RecorderService;

class ReplayWidget final : public Widget {
public:
  ReplayWidget(RecorderService& recorder, bool vertical, bool hideInactive)
      : m_recorder(recorder), m_vertical(vertical), m_hideInactive(hideInactive) {}

  void create() override;
  bool wantsBarHoverHighlight() const noexcept override { return false; }

private:
  void doLayout(Renderer& renderer, float containerWidth, float containerHeight) override;
  RecorderService& m_recorder;
  bool m_vertical;
  bool m_hideInactive;
  bool m_available = false;
  std::chrono::steady_clock::time_point m_nextAvailabilityCheck;
  Button* m_action = nullptr;
  Button* m_stop = nullptr;
};
