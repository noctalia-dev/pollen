#pragma once

#include "shell/bar/widget.h"

#include <chrono>

class Glyph;
class RecorderService;

class RecorderWidget final : public Widget {
public:
  RecorderWidget(const RecorderService& recorder, bool vertical) : m_recorder(recorder), m_vertical(vertical) {}

  void create() override;
  bool wantsSecondTicks() const override { return m_recording; }

private:
  void doLayout(Renderer& renderer, float containerWidth, float containerHeight) override;
  TooltipContent tooltip() const;

  const RecorderService& m_recorder;
  bool m_vertical;
  std::chrono::steady_clock::time_point m_nextAvailabilityCheck;
  bool m_available = false;
  bool m_recording = false;
  Glyph* m_glyph = nullptr;
  Label* m_elapsed = nullptr;
};
