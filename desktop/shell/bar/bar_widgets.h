#pragma once

struct BarContext;
struct BarInstance;

// Fills the lanes with the widgets the bar's config names.
void createBarWidgets(BarInstance& instance, const BarContext& context);

// Builds the widgets and mounts them in the lane sections of the scene.
void mountBarWidgets(BarInstance& instance, const BarContext& context);
