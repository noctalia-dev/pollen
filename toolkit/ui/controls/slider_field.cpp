#include "ui/controls/slider_field.h"

#include "ui/builders.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace ui {
  std::unique_ptr<Flex> sliderField(SliderFieldProps props) {
    const bool stretch = !props.sliderWidth;
    auto controls =
        row({.align = FlexAlign::Center, .gap = Style::spaceSm, .fillWidth = stretch, .flexGrow = stretch ? 1.F : 0.F});
    const float height = stretch ? Style::controlHeightSm : Style::controlHeight;
    auto thumb = slider({
        .minValue = props.minValue,
        .maxValue = props.maxValue,
        .step = props.step,
        .value = props.value,
        .enabled = props.enabled,
        .controlHeight = height,
        .width = props.sliderWidth,
        .height = height,
        .flexGrow = stretch ? 1.F : 0.F,
        .onDragEnd = props.onCommit,
    });
    const auto format = [scale = props.unitsPerDisplayUnit, precision = props.precision](double value) {
      return precision ? StringUtils::formatFixedDotDecimal(value / scale, *precision)
                       : std::format("{:.12g}", value / scale);
    };
    const auto minimum = format(props.minValue);
    const auto maximum = format(props.maxValue);
    auto box = input({
        .value = props.precision ? format(props.value)
                                 : StringUtils::formatDotDecimal(props.value / props.unitsPerDisplayUnit),
        .font = TextFont{.size = Style::fontSizeCaption},
        .controlHeight = Style::controlHeightSm,
        .horizontalPadding = Style::spaceXs,
        .minLayoutWidth = stretch ? 62.F : 50.F,
        .textAlign = stretch ? std::optional{TextAlign::End} : std::nullopt,
        .enabled = props.enabled,
        .height = Style::controlHeightSm,
        .submitOnFocusLoss = static_cast<bool>(props.read),
    });
    box->setWidthSample(minimum.size() > maximum.size() ? minimum : maximum);
    if (!props.tabFocusKey.empty()) {
      box->inputArea()->setTabFocusKey(std::string(props.tabFocusKey));
    }
    box->setOnChange([box = box.get()](const std::string&) {
      box->setInvalid(false);
      box->setSubmitOnFocusLoss(true);
    });
    const auto sync = [box = box.get(), format, submitOnBlur = static_cast<bool>(props.read)](double value) {
      box->setInvalid(false);
      box->setSubmitOnFocusLoss(submitOnBlur);
      box->setValue(format(value));
    };
    const auto moved = [sync, write = props.write](double value) {
      if (write(value)) {
        sync(value);
      }
    };
    thumb->setOnValueChanged(moved);
    box->setOnSubmit([box = box.get(), moved, step = props.step, thumb = thumb.get(), format, sync,
                      read = std::move(props.read), write = std::move(props.write),
                      onCommit = std::move(props.onCommit), lowest = props.typedMinimum.value_or(props.minValue),
                      highest = props.typedMaximum.value_or(props.maxValue), scale = props.unitsPerDisplayUnit,
                      integer = props.integerInput](const std::string& text) {
      const double before = read ? read() : thumb->value();
      // An inherited value can be outside the slider range or between steps.
      if (read && text == format(before)) {
        box->setInvalid(false);
        return;
      }
      const auto parsed = StringUtils::parseDotDecimal<double>(text);
      if (!parsed
          || *parsed < lowest / scale
          || *parsed > highest / scale
          || (integer && text.find_first_of(".eE") != std::string::npos)) {
        box->setInvalid(true);
        return;
      }
      const double value = *parsed * scale;
      double snapped;
      if (value < thumb->minValue() || value > thumb->maxValue()) {
        // The thumb rests at the end of its track, which is not the value to write.
        thumb->setOnValueChanged({});
        thumb->setValue(value);
        thumb->setOnValueChanged(moved);
        const double origin = thumb->minValue();
        snapped = step > 0 ? std::clamp(origin + std::round((value - origin) / step) * step, lowest, highest) : value;
      } else {
        thumb->setValue(value);
        snapped = thumb->value();
      }
      // The slider skips its callback if its thumb was already at this step.
      if (read && read() != snapped) {
        write(snapped);
      }
      sync(snapped);
      if (onCommit && before != snapped) {
        onCommit();
      }
    });
    controls->addChild(std::move(thumb));
    controls->addChild(std::move(box));
    if (!props.suffix.empty()) {
      controls->addChild(label(
          {.text = std::string(props.suffix),
           .font = {.size = Style::fontSizeCaption},
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
           .maxLines = 1}
      ));
    }
    return controls;
  }
} // namespace ui
