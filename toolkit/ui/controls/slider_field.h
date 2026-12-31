#pragma once

#include "ui/controls/flex.h"

#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace ui {
  struct SliderFieldProps {
    double minValue;
    double maxValue;
    // What the text box accepts when that is more than the track covers.
    std::optional<double> typedMinimum;
    std::optional<double> typedMaximum;
    double step;
    double value;
    bool enabled = true;
    bool integerInput = false;
    double unitsPerDisplayUnit = 1.0;
    std::optional<int> precision;
    std::string_view suffix;
    std::string_view tabFocusKey;
    std::optional<float> sliderWidth;
    std::function<double()> read;
    std::function<bool(double)> write;
    std::function<void()> onCommit;
  };

  [[nodiscard]] std::unique_ptr<Flex> sliderField(SliderFieldProps props);
} // namespace ui
