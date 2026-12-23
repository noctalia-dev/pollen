#pragma once

#include "render/scene/node.h"

class Spacer : public Node {
public:
  Spacer();

  void setSize(float width, float height) override;

protected:
  void doLayout(Renderer& renderer) override;
  LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override;

private:
  LayoutSize m_naturalSize{};
};
