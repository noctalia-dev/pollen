#pragma once

#include "wayland/surface.h"

#include <vector>

struct BarInstance;
class Node;

bool pointInsideNode(const Node* node, float sceneX, float sceneY);

// True on the parts of the bar no widget covers.
bool isBarEmptySpace(const BarInstance& instance, float sceneX, float sceneY);

// Surface-local rects the bar takes pointer input on.
// The trigger spans the screen edge. Only the actual bar bridges the rest of the edge gap.
void appendBarInputRegion(const BarInstance& instance, std::vector<InputRect>& rects);
