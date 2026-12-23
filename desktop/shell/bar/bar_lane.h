#pragma once

#include "core/timer_manager.h"
#include "shell/bar/widget.h"

#include <memory>
#include <vector>

class Box;
class Flex;
class Node;

struct BarCapsuleRun {
  Node* shell = nullptr;
  Box* bg = nullptr;
  Flex* container = nullptr;
  Node* content = nullptr;
  WidgetBarCapsuleSpec spec{};
  float contentScale = 1.0F;
  // Capsule geometry can exist without a painted fill or border.
  bool hasPaintedCapsuleBackground = false;
  std::vector<Widget*> widgets;
  // Hover highlight overlays, parallel to `widgets` for group runs; one shared box for single runs.
  std::vector<Box*> hoverBoxes;
  bool accordion = false;
  // Unfold animation time in milliseconds. Always overwritten from the group's accordion_duration
  // setting (default kBarRevealDurationMs) when the run is built.
  float accordionDurationMs = static_cast<float>(kBarRevealDurationMs);
  // Hover time in milliseconds before unfolding starts (expand only; collapse is immediate).
  float accordionDelayMs = static_cast<float>(kBarRevealDelayMs);
  // Pending delayed expand; cancelled when the pointer leaves, the state resolves, or the run dies.
  Timer accordionDelayTimer;
  // Clips accordion members to the reveal window (inside the capsule padding).
  Node* accordionClip = nullptr;
  BarAccordionDirection accordionDirection = BarAccordionDirection::End;
  bool accordionExpanded = false;
  float accordionProgress = 0.0F; // 0 = collapsed, 1 = fully expanded
};

// One of a bar's start, center and end groups of widgets. The slot clips the section.
struct BarLane {
  Node* slot = nullptr;
  Flex* section = nullptr;
  std::vector<std::unique_ptr<Widget>> widgets;
  std::vector<BarCapsuleRun> runs;
};
