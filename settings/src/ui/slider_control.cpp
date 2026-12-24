#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <cmath>

namespace pollen::parts {
  namespace {
    struct SliderUnit {
      std::string_view suffix;
      double scale = 1;
      int precision = 0;

      std::string format(double value) const { return StringUtils::formatFixedDotDecimal(value / scale, precision); }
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
    const auto initial = read();
    auto controls = row(Style::spaceSm);
    auto slider = ui::slider({
        .minValue = field.minimum,
        .maxValue = field.maximum,
        .step = field.step,
        .value = initial,
        .enabled = active,
        .wheelAdjustEnabled = false,
        .width = Style::sliderDefaultWidth,
        .height = Style::controlHeight,
        .onDragEnd = onCommit,
    });
    const auto widest = std::max(unit.format(field.minimum).size(), unit.format(field.maximum).size());
    auto input = ui::input({
        .value = unit.format(initial),
        .font = TextFont{.size = Style::fontSizeCaption},
        .controlHeight = Style::controlHeightSm,
        .horizontalPadding = Style::spaceXs,
        .enabled = active,
        .width = widest > 5 ? 72.F : 50.F,
        .height = Style::controlHeightSm,
        .submitOnFocusLoss = true,
    });
    input->inputArea()->setTabFocusKey(field.id);
    auto* box = input.get();
    input->setOnChange([box](const std::string&) { box->setInvalid(false); });
    input->setOnSubmit([&field, read, write, box, thumb = slider.get(), unit, onCommit](const std::string& value) {
      const int before = read();
      // An inherited value can be outside the slider range or between steps.
      if (value == unit.format(before)) {
        box->setInvalid(false);
        return;
      }
      const auto parsed = StringUtils::parseDotDecimal<double>(value);
      if (!parsed || *parsed < field.minimum / unit.scale || *parsed > field.maximum / unit.scale) {
        box->setInvalid(true);
        return;
      }
      thumb->setValue(*parsed * unit.scale);
      const double snapped = thumb->value();
      // The slider skips its callback if its thumb was already at this step.
      if (read() != snapped) {
        write(static_cast<int>(std::lround(snapped)));
      }
      box->setInvalid(false);
      box->setValue(unit.format(snapped));
      if (onCommit && before != snapped) {
        onCommit();
      }
    });
    slider->setOnValueChanged([box, unit, write](double value) {
      if (write(static_cast<int>(std::lround(value)))) {
        box->setInvalid(false);
        box->setValue(unit.format(value));
      }
    });
    controls->addChild(std::move(slider));
    controls->addChild(std::move(input));
    if (!unit.suffix.empty()) {
      controls->addChild(text(unit.suffix, Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
    }
    return controls;
  }
} // namespace pollen::parts
