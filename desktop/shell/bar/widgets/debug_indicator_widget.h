#pragma once

#ifndef NDEBUG

#include "shell/bar/widget.h"

class Glyph;

class DebugIndicatorWidget : public Widget {
public:
  void create() override;

private:
  void doLayout(Renderer& renderer, float containerWidth, float containerHeight) override;

  Glyph* m_glyph = nullptr;
};

#endif
