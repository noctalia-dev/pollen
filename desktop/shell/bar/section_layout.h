#pragma once

struct BarInstance;
class Renderer;

// Measures against the configured surface, then places the body, lanes and their hit targets.
void layoutBarSections(BarInstance& instance, Renderer& renderer);
