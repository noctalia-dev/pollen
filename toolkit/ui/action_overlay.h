#pragma once

#include <functional>

class Box;

struct ActionOverlayOptions {
  bool selected = false;
  bool borderAtRest = true;
};

// Makes a fixed-size Box clickable and keyboard-activatable (Enter/Space),
// styling its fill and border with itemStateBorder().
void addActionOverlay(Box& box, std::function<void()> onActivate, ActionOverlayOptions options = {});
