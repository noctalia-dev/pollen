#include "ui/controls/spacer.h"

Spacer::Spacer() { setFlexGrow(1.0F); }

void Spacer::setSize(float width, float height) {
  if (!arrangingByLayout()) {
    m_naturalSize = {.width = width, .height = height};
  }
  Node::setSize(width, height);
}

void Spacer::doLayout(Renderer& /*renderer*/) {}

// The arranged size is a share of spare space. Reporting it as content would grow the parent on every layout.
LayoutSize Spacer::doMeasure(Renderer& /*renderer*/, const LayoutConstraints& constraints) {
  return constraints.constrain(m_naturalSize);
}
