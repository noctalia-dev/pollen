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
      Model& model, const Setting& field, const Setting* upper, bool active, std::function<void()> onChange,
      std::function<void()> onCommit
  ) {
    const auto unit = sliderUnit(field.unit);
    const auto initial = std::get<int>(model.get(field));
    auto controls = row(Style::spaceSm);
    const auto number = [&](const Setting& s, auto setValue) {
      const auto widest = std::max(unit.format(s.minimum).size(), unit.format(s.maximum).size());
      auto input = ui::input({
          .value = unit.format(std::get<int>(model.get(s))),
          .fontSize = Style::fontSizeCaption,
          .controlHeight = Style::controlHeightSm,
          .horizontalPadding = Style::spaceXs,
          .enabled = active,
          .width = widest > 5 ? 72.F : 50.F,
          .height = Style::controlHeightSm,
          .submitOnFocusLoss = true,
      });
      input->inputArea()->setTabFocusKey(s.id);
      auto* box = input.get();
      input->setOnChange([box](const std::string&) { box->setInvalid(false); });
      input->setOnSubmit([&s, &model, box, unit, setValue, onChange, onCommit](const std::string& value) {
        const int before = std::get<int>(model.get(s));
        // An inherited value can be outside the slider range or between steps.
        if (value == unit.format(before)) {
          box->setInvalid(false);
          return;
        }
        const auto parsed = StringUtils::parseDotDecimal<double>(value);
        if (!parsed || *parsed < s.minimum / unit.scale || *parsed > s.maximum / unit.scale) {
          box->setInvalid(true);
          return;
        }
        const double snapped = setValue(*parsed * unit.scale);
        // The slider skips its callback if its thumb was already at this step.
        if (std::get<int>(model.get(s)) != snapped && model.set(s, static_cast<int>(std::lround(snapped)))) {
          onChange();
        }
        box->setInvalid(false);
        box->setValue(unit.format(snapped));
        if (onCommit && before != snapped) {
          onCommit();
        }
      });
      return input;
    };
    const auto changed = [&](const Setting& s, Input* box) {
      return [&model, &s, box, unit, onChange](double value) {
        if (model.set(s, static_cast<int>(std::lround(value)))) {
          box->setInvalid(false);
          box->setValue(unit.format(value));
          onChange();
        }
      };
    };

    if (upper) {
      auto slider = ui::rangeSlider({
          .minValue = field.minimum,
          .maxValue = field.maximum,
          .step = field.step,
          .lowValue = initial,
          .highValue = std::get<int>(model.get(*upper)),
          .enabled = active,
          .width = Style::sliderDefaultWidth,
          .height = Style::controlHeight,
          .onDragEnd = onCommit,
      });
      auto low = number(field, [ptr = slider.get()](double v) {
        ptr->setLowValue(v);
        return ptr->lowValue();
      });
      auto high = number(*upper, [ptr = slider.get()](double v) {
        ptr->setHighValue(v);
        return ptr->highValue();
      });
      slider->setOnLowChanged(changed(field, low.get()));
      slider->setOnHighChanged(changed(*upper, high.get()));
      controls->addChild(std::move(slider));
      controls->addChild(std::move(low));
      controls->addChild(text("–", Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
      controls->addChild(std::move(high));
    } else {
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
      auto input = number(field, [ptr = slider.get()](double v) {
        ptr->setValue(v);
        return ptr->value();
      });
      slider->setOnValueChanged(changed(field, input.get()));
      controls->addChild(std::move(slider));
      controls->addChild(std::move(input));
    }
    if (!unit.suffix.empty()) {
      controls->addChild(text(unit.suffix, Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
    }
    return controls;
  }
} // namespace pollen::parts
