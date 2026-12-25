#pragma once

#include "ui/builders.h"
#include "ui/style.h"

namespace ui {
  struct ColorFieldProps {
    std::string_view value;
    std::string emptyLabel;
    std::string customLabel;
    std::function<std::string(std::string_view)> roleLabel;
    bool hexOnly = false;
    bool enabled = true;
    float height = Style::controlHeight;
    std::function<float(const std::vector<std::string>&)> width;
    std::function<void(const std::string&)> apply;
    std::function<void(Color)> pick;
  };

  std::unique_ptr<Node> colorField(ColorFieldProps props);

  struct PickerFieldProps {
    InputProps input;
    bool glyph = false;
    std::string tooltip;
    std::string focusKey;
    std::optional<float> width;
    std::function<void(const std::string&)> pick;
  };

  std::unique_ptr<Node> pickerField(PickerFieldProps props);
} // namespace ui
