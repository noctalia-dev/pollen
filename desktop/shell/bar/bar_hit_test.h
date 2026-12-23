#pragma once

#include "wayland/surface.h"

#include <vector>

struct BarInstance;
class Node;

bool pointInsideNode(const Node* node, float sceneX, float sceneY);

// True on the parts of the bar no widget covers.
bool isBarDeadZone(const BarInstance& instance, float sceneX, float sceneY);

// Surface-local rects the bar takes pointer input on.
// The only path across the edge gap is along the actual bar, never its transparent inward pad.
void appendBarInputRegion(const BarInstance& instance, std::vector<InputRect>& rects);
