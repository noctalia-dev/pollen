#include "ui/controls/slider_field.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <cmath>

namespace pollen::parts {
  namespace {
    struct SliderUnit {
      std::string_view suffix;
      double scale = 1;
      int precision = 0;
    };

    SliderUnit sliderUnit(std::string_view unit) {
      if (unit.starts_with(" × 0.1 ")) {
        return {unit.substr(std::string_view(" × 0.1 ").size()), 10, 1};
      }
      if (unit == " × 0.01 px") {
        return {"px", 100, 2};
      }
      if (unit == " × 0.01") {
        return {"", 100, 2};
      }
      return {StringUtils::trimView(unit)};
    }
  } // namespace

  std::unique_ptr<Flex> sliderControl(
      Model& model, const Setting& field, bool active, const std::function<void()>& onChange,
      const std::function<void()>& onCommit
  ) {
    return sliderControl(
        field, active, [&model, &field] { return std::get<int>(model.get(field)); },
        [&model, &field, onChange](int value) {
          if (!model.set(field, value)) {
            return false;
          }
          onChange();
          return true;
        },
        onCommit
    );
  }

  std::unique_ptr<Flex> sliderControl(
      const Setting& field, bool active, const std::function<int()>& read, const std::function<bool(int)>& write,
      const std::function<void()>& onCommit
  ) {
    const auto unit = sliderUnit(field.unit);
    return ui::sliderField({
        .minValue = static_cast<double>(field.controlMinimum.value_or(field.minimum)),
        .maxValue = static_cast<double>(field.controlMaximum.value_or(field.maximum)),
        .typedMinimum = field.minimum,
        .typedMaximum = field.maximum,
        .step = static_cast<double>(field.step),
        .value = static_cast<double>(read()),
        .enabled = active,
        .unitsPerDisplayUnit = unit.scale,
        .precision = unit.precision,
        .suffix = unit.suffix,
        .tabFocusKey = field.id,
        .sliderWidth = Style::sliderDefaultWidth,
        .read = read,
        .write = [write](double value) { return write(static_cast<int>(std::lround(value))); },
        .onCommit = onCommit,
    });
  }
} // namespace pollen::parts
