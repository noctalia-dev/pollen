#include "capture/annotation_backdrop_panel.h"

#include "capture/annotation_popovers.h"
#include "cursor-shape-v1-client-protocol.h"
#include "i18n/i18n.h"
#include "render/core/color.h"
#include "render/core/renderer.h"
#include "render/scene/input_area.h"
#include "render/scene/input_dispatcher.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/flex.h"
#include "ui/controls/input.h"
#include "ui/controls/label.h"
#include "ui/controls/separator.h"
#include "ui/controls/slider.h"
#include "ui/controls/toggle.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <string>
#include <utility>

namespace capture {
  namespace {

    constexpr float kGradientChipSize = 22.0F;
    // Rows stretch to this width, so toggles, chip strip and value boxes share one right edge.
    constexpr float kBackdropPanelContentWidth = 300.0F;
    constexpr float kBackdropLabelWidth = 72.0F;
    // Value box width matches the settings slider rows.
    constexpr float kBackdropValueWidth = 50.0F;

    struct GradientPreset {
      ColorSpec start;
      ColorSpec end;
      const char* tooltipKey;
    };

    using GradientPresets = std::array<GradientPreset, AnnotationBackdropPanel::kGradientPresetCount>;

    const GradientPresets& gradientPresets() {
      static const GradientPresets presets = {{
          {colorSpecFromRole(ColorRole::Primary), colorSpecFromRole(ColorRole::Tertiary),
           "bar.annotate.gradient-theme"},
          {colorSpecFromRole(ColorRole::Primary), colorSpecFromRole(ColorRole::Secondary),
           "bar.annotate.gradient-theme-accent"},
          {colorSpecFromRole(ColorRole::PrimaryContainer), colorSpecFromRole(ColorRole::TertiaryContainer),
           "bar.annotate.gradient-theme-soft"},
          {colorSpecFromRole(ColorRole::SurfaceContainer), colorSpecFromRole(ColorRole::SurfaceContainerHigh),
           "bar.annotate.gradient-theme-subtle"},
          {fixedColorSpec(rgbHex(0x232526)), fixedColorSpec(rgbHex(0x414345)), "bar.annotate.gradient-graphite"},
          {fixedColorSpec(rgbHex(0xE0E0E0)), fixedColorSpec(rgbHex(0xFAFAFA)), "bar.annotate.gradient-paper"},
          {fixedColorSpec(rgbHex(0x2F80ED)), fixedColorSpec(rgbHex(0x56CCF2)), "bar.annotate.gradient-sky"},
          {fixedColorSpec(rgbHex(0x00B09B)), fixedColorSpec(rgbHex(0x96C93D)), "bar.annotate.gradient-mint"},
          {fixedColorSpec(rgbHex(0xFF7E5F)), fixedColorSpec(rgbHex(0xFEB47B)), "bar.annotate.gradient-sunset"},
      }};
      return presets;
    }

    enum class BackdropSlider : std::uint8_t {
      Angle,
      Padding,
      Radius,
      ShadowBlur,
      ShadowOpacity,
      ShadowOffsetX,
      ShadowOffsetY
    };

    // Values are in the units the panel shows (whole degrees, pixels, 0..1 opacity).
    struct BackdropSliderSpec {
      const char* labelKey;
      double minValue;
      double maxValue;
      double step;
      double (*get)(const ScreenshotBackdropSettings&);
      void (*set)(ScreenshotBackdropSettings&, double);
    };

    std::int32_t toPixels(double v) { return static_cast<std::int32_t>(std::lround(v)); }
    // Whole-step sliders show integers; fractional ones (opacity) two decimals, like settings sliders.
    std::string formatBackdropValue(const BackdropSliderSpec& spec, double v) {
      return spec.step >= 1.0 ? std::format("{}", std::lround(v)) : StringUtils::formatFixedDotDecimal(v, 2);
    }

    using BackdropSliders = std::array<BackdropSliderSpec, AnnotationBackdropPanel::kSliderCount>;

    const BackdropSliders& backdropSliders() {
      static const BackdropSliders specs = {{
          {"bar.annotate.backdrop-angle", 0.0, 360.0, 5.0,
           [](const ScreenshotBackdropSettings& s) { return static_cast<double>(s.gradientAngle); },
           [](ScreenshotBackdropSettings& s, double v) { s.gradientAngle = static_cast<float>(v); }},
          {"bar.annotate.backdrop-padding", 0.0, 256.0, 4.0,
           [](const ScreenshotBackdropSettings& s) { return static_cast<double>(s.padding); },
           [](ScreenshotBackdropSettings& s, double v) { s.padding = toPixels(v); }},
          {"bar.annotate.backdrop-radius", 0.0, 64.0, 1.0,
           [](const ScreenshotBackdropSettings& s) { return static_cast<double>(s.cornerRadius); },
           [](ScreenshotBackdropSettings& s, double v) { s.cornerRadius = toPixels(v); }},
          {"bar.annotate.backdrop-shadow-blur", 0.0, 100.0, 1.0,
           [](const ScreenshotBackdropSettings& s) { return static_cast<double>(s.shadowBlur); },
           [](ScreenshotBackdropSettings& s, double v) { s.shadowBlur = toPixels(v); }},
          {"bar.annotate.backdrop-shadow-opacity", 0.0, 1.0, 0.01,
           [](const ScreenshotBackdropSettings& s) { return static_cast<double>(s.shadowOpacity); },
           [](ScreenshotBackdropSettings& s, double v) { s.shadowOpacity = static_cast<float>(v); }},
          {"bar.annotate.backdrop-shadow-offset-x", -64.0, 64.0, 1.0,
           [](const ScreenshotBackdropSettings& s) { return static_cast<double>(s.shadowOffsetX); },
           [](ScreenshotBackdropSettings& s, double v) { s.shadowOffsetX = toPixels(v); }},
          {"bar.annotate.backdrop-shadow-offset-y", -64.0, 64.0, 1.0,
           [](const ScreenshotBackdropSettings& s) { return static_cast<double>(s.shadowOffsetY); },
           [](ScreenshotBackdropSettings& s, double v) { s.shadowOffsetY = toPixels(v); }},
      }};
      return specs;
    }

    void paintGradientChip(Box& box, const GradientPreset& preset, bool selected) {
      const Color start = resolveColorSpec(preset.start);
      const Color end = resolveColorSpec(preset.end);
      box.setStyle(
          RoundedRectStyle{
              .fill = start,
              .border = colorForRole(selected ? ColorRole::Primary : ColorRole::OutlineVariant),
              .fillMode = FillMode::LinearGradient,
              .gradientDirection = GradientDirection::Horizontal,
              .gradientStops =
                  {GradientStop{0.0F, start}, GradientStop{0.0F, start}, GradientStop{1.0F, end},
                   GradientStop{1.0F, end}},
              .borderWidth = selected ? 2.5F : Style::borderWidth,
          }
      );
      box.setStyleRadius(Style::radiusSm);
    }

  } // namespace

  std::unique_ptr<Flex> AnnotationBackdropPanel::build(const ScreenshotBackdropSettings& settings, EditCallback edit) {
    auto panel = ui::column({
        .align = FlexAlign::Stretch,
        .gap = Style::spaceSm,
        .paddingV = Style::spaceMd,
        .paddingH = Style::spaceMd,
        .fill = annotationPanelFill(),
        .styleRadius = Style::radiusXl,
        .border = colorSpecFromRole(ColorRole::OutlineVariant),
        .borderWidth = Style::borderWidth,
        .width = kBackdropPanelContentWidth + (2.0F * Style::spaceMd),
        .visible = false,
        .participatesInLayout = false,
    });

    // Label on the left, switch flush with the panel's right edge.
    const auto toggleRow = [](const char* key, bool checked, bool strong, std::function<void(bool)> onChange) {
      auto row = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm});
      row->addChild(
          ui::label({
              .text = i18n::tr(key),
              .fontSize = strong ? Style::fontSizeBody : Style::fontSizeCaption,
              .fontWeight = strong ? FontWeight::Bold : FontWeight::Normal,
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .flexGrow = 1.0F,
          })
      );
      row->addChild(ui::toggle({.checked = checked, .toggleSize = ToggleSize::Small, .onChange = std::move(onChange)}));
      return row;
    };

    // Same cluster as a settings slider: track plus editable value box.
    const auto sliderRow = [this, &settings, &edit](BackdropSlider which) {
      const auto index = static_cast<std::size_t>(which);
      const BackdropSliderSpec& spec = backdropSliders()[index];
      const double value = spec.get(settings);
      auto row = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm});
      row->addChild(
          ui::label({
              .text = i18n::tr(spec.labelKey),
              .fontSize = Style::fontSizeCaption,
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .minWidth = kBackdropLabelWidth,
              .maxWidth = kBackdropLabelWidth,
          })
      );

      Input* valueInput = nullptr;
      auto input = ui::input({
          .out = &valueInput,
          .value = formatBackdropValue(spec, value),
          .fontSize = Style::fontSizeCaption,
          .controlHeight = Style::controlHeightSm,
          .horizontalPadding = Style::spaceXs,
          .width = kBackdropValueWidth,
          .height = Style::controlHeightSm,
      });

      Slider* slider = nullptr;
      row->addChild(
          ui::slider({
              .out = &slider,
              .minValue = spec.minValue,
              .maxValue = spec.maxValue,
              .step = spec.step,
              .value = value,
              .flexGrow = 1.0F,
              .onValueChanged = [edit, index, valueInput](double next) {
                valueInput->setInvalid(false);
                valueInput->setValue(formatBackdropValue(backdropSliders()[index], next));
                edit([index, next](ScreenshotBackdropSettings& backdrop) {
                  backdropSliders()[index].set(backdrop, next);
                });
              },
          })
      );

      const auto commitText = [edit, index, slider, valueInput](const std::string& text) {
        const BackdropSliderSpec& sliderSpec = backdropSliders()[index];
        const auto parsed = StringUtils::parseDotDecimal<double>(text);
        if (!parsed.has_value() || *parsed < sliderSpec.minValue || *parsed > sliderSpec.maxValue) {
          valueInput->setInvalid(true);
          return;
        }
        slider->setValue(*parsed);
        const double snapped = slider->value();
        valueInput->setInvalid(false);
        valueInput->setValue(formatBackdropValue(sliderSpec, snapped));
        edit([index, snapped](ScreenshotBackdropSettings& backdrop) {
          backdropSliders()[index].set(backdrop, snapped);
        });
      };
      valueInput->setOnChange([valueInput](const std::string& /*text*/) { valueInput->setInvalid(false); });
      valueInput->setOnSubmit(commitText);
      valueInput->setOnFocusLoss([commitText, valueInput] { commitText(valueInput->value()); });
      m_valueInputs[index] = valueInput;
      row->addChild(std::move(input));
      return row;
    };

    panel->addChild(toggleRow("bar.annotate.backdrop-enabled", settings.enabled, true, [edit](bool on) {
      edit([on](ScreenshotBackdropSettings& backdrop) { backdrop.enabled = on; });
    }));

    auto body = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceSm});
    body->addChild(ui::separator({}));
    body->addChild(toggleRow("bar.annotate.backdrop-gradient", settings.gradient, false, [edit](bool on) {
      edit([on](ScreenshotBackdropSettings& backdrop) { backdrop.gradient = on; });
    }));

    auto gradientRows = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceSm});
    auto chips = ui::row({.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween});
    const auto& presets = gradientPresets();
    for (std::size_t i = 0; i < presets.size(); ++i) {
      auto chip = ui::inputArea({
          .cursorShape = WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
          .tooltip = i18n::tr(presets[i].tooltipKey),
          .width = kGradientChipSize,
          .height = kGradientChipSize,
          .onClick = [edit, i](const InputArea::PointerData& /*data*/) {
            edit([i](ScreenshotBackdropSettings& backdrop) {
              backdrop.gradientStart = gradientPresets()[i].start;
              backdrop.gradientEnd = gradientPresets()[i].end;
              backdrop.gradient = true;
            });
          },
      });
      m_gradientChips[i] =
          static_cast<Box*>(chip->addChild(ui::box({.width = kGradientChipSize, .height = kGradientChipSize})));
      chips->addChild(std::move(chip));
    }
    gradientRows->addChild(std::move(chips));
    gradientRows->addChild(sliderRow(BackdropSlider::Angle));
    m_gradientRows = static_cast<Flex*>(body->addChild(std::move(gradientRows)));

    body->addChild(sliderRow(BackdropSlider::Padding));
    body->addChild(sliderRow(BackdropSlider::Radius));
    body->addChild(ui::separator({}));
    body->addChild(toggleRow("bar.annotate.backdrop-shadow", settings.shadow, false, [edit](bool on) {
      edit([on](ScreenshotBackdropSettings& backdrop) { backdrop.shadow = on; });
    }));

    auto shadowRows = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceSm});
    shadowRows->addChild(sliderRow(BackdropSlider::ShadowBlur));
    shadowRows->addChild(sliderRow(BackdropSlider::ShadowOpacity));
    shadowRows->addChild(sliderRow(BackdropSlider::ShadowOffsetX));
    shadowRows->addChild(sliderRow(BackdropSlider::ShadowOffsetY));
    m_shadowRows = static_cast<Flex*>(body->addChild(std::move(shadowRows)));

    m_body = static_cast<Flex*>(panel->addChild(std::move(body)));
    m_panel = panel.get();
    return panel;
  }

  void AnnotationBackdropPanel::refresh(const ScreenshotBackdropSettings& settings, bool open, Renderer* renderer) {
    if (m_panel == nullptr) {
      return;
    }
    bool needsLayout = showAnnotationNode(m_panel, open);
    needsLayout = showAnnotationNode(m_body, settings.enabled) || needsLayout;
    needsLayout = showAnnotationNode(m_gradientRows, settings.gradient) || needsLayout;
    needsLayout = showAnnotationNode(m_shadowRows, settings.shadow) || needsLayout;

    int marked = -1;
    const auto& presets = gradientPresets();
    for (std::size_t i = 0; i < presets.size(); ++i) {
      if (settings.gradientStart == presets[i].start && settings.gradientEnd == presets[i].end) {
        marked = static_cast<int>(i);
        break;
      }
    }
    if (marked != m_markedGradient) {
      for (std::size_t i = 0; i < presets.size(); ++i) {
        if (m_gradientChips[i] != nullptr) {
          paintGradientChip(*m_gradientChips[i], presets[i], static_cast<int>(i) == marked);
        }
      }
      m_markedGradient = marked;
    }

    // The surface does not lay out the overlay scene itself; edits in a value box mark the panel
    // layout-dirty and only a panel relayout moves the caret to the new text.
    if ((needsLayout || m_panel->layoutDirty()) && renderer != nullptr) {
      m_panel->layout(*renderer);
    }
  }

  void AnnotationBackdropPanel::position(const Flex& toolbar, float surfaceWidth, float surfaceHeight) {
    if (m_panel == nullptr) {
      return;
    }
    placeAnnotationPanel(
        *m_panel, toolbar, toolbar.x() + toolbar.width() - m_panel->width(), surfaceWidth, surfaceHeight
    );
  }

  bool AnnotationBackdropPanel::inputFocused(const InputDispatcher& dispatcher) const {
    const InputArea* focused = dispatcher.focusedArea();
    return focused != nullptr && std::ranges::any_of(m_valueInputs, [focused](const Input* input) {
             return input != nullptr && input->inputArea() == focused;
           });
  }

} // namespace capture
