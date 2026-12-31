#pragma once

#include "core/timer_manager.h"
#include "shell/bar/widget.h"

#include <memory>
#include <vector>

class Box;
class Flex;
class Node;

struct BarWidgetRun {
  Node* shell = nullptr;
  Box* bg = nullptr;
  Flex* container = nullptr;
  Node* content = nullptr;
  WidgetBackgroundSpec spec{};
  float contentScale = 1.0F;
  std::vector<Widget*> widgets;
  Widget* accordionAnchor = nullptr;
  bool accordion = false;
  // Unfold animation time in milliseconds. Always overwritten from the group's accordion_duration
  // setting (default kBarRevealDurationMs) when the run is built.
  float accordionDurationMs = static_cast<float>(kBarRevealDurationMs);
  // Hover time in milliseconds before unfolding starts (expand only; collapse is immediate).
  float accordionDelayMs = static_cast<float>(kBarRevealDelayMs);
  // Pending delayed expand; cancelled when the pointer leaves, the state resolves, or the run dies.
  Timer accordionDelayTimer;
  // Clips accordion members to the reveal window inside any background padding.
  Node* accordionClip = nullptr;
  BarAccordionDirection accordionDirection = BarAccordionDirection::End;
  bool accordionExpanded = false;
  AnimationManager::Id accordionAnimId = 0;
  float accordionProgress = 0.0F; // 0 = collapsed, 1 = fully expanded
};

// One of a bar's start, center and end groups of widgets. The slot clips the section.
struct BarLane {
  Node* slot = nullptr;
  Flex* section = nullptr;
  std::vector<std::unique_ptr<Widget>> widgets;
  std::vector<BarWidgetRun> runs;
};
