#pragma once

#include <functional>
#include <memory>
#include <string>

class Button;

// Icon-only buttons show the label as their tooltip.
std::unique_ptr<Button> clipboardActionButton(
    float scale, Button** out, std::string glyph, std::string label, std::function<void()> onClick,
    bool iconOnly = false
);
