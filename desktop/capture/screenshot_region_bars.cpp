#include "capture/screenshot_region_bars.h"

#include "i18n/i18n.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/label.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/wayland_connection.h"

namespace {

  std::string outputPickerLabel(const WaylandOutput& output) {
    if (!output.connectorName.empty()) {
      return output.connectorName;
    }
    if (!output.description.empty()) {
      return output.description;
    }
    return "Display";
  }

} // namespace

namespace capture {

  std::unique_ptr<Flex>
  buildFullscreenPickerBar(const WaylandConnection& wayland, const std::function<void(wl_output*)>& onPick) {
    auto bar = ui::row(
        {
            .align = FlexAlign::Center,
            .justify = FlexJustify::Center,
            .gap = Style::spaceSm,
            .paddingV = Style::spaceSm,
            .paddingH = Style::spaceMd,
            .configure = [](Flex& control) { control.setCardStyle(1.0F, 0.94F, true); },
        },
        ui::label({
            .text = i18n::tr("bar.screenshot.choose-display"),
            .fontSize = Style::fontSizeCaption,
            .color = colorSpecFromRole(ColorRole::OnSurface),
        })
    );

    for (const auto& out : wayland.outputs()) {
      if (out.output == nullptr || out.logicalWidth <= 0 || out.logicalHeight <= 0) {
        continue;
      }
      bar->addChild(
          ui::button({
              .text = outputPickerLabel(out),
              .variant = ButtonVariant::Outline,
              .onClick = [onPick, output = out.output] { onPick(output); },
          })
      );
    }

    return bar;
  }

  std::unique_ptr<Flex> buildConfirmHintBar(Label*& hintOut) {
    return ui::row(
        {
            .align = FlexAlign::Center,
            .justify = FlexJustify::Center,
            .paddingV = Style::spaceSm,
            .paddingH = Style::spaceMd,
            .visible = false,
            .configure = [](Flex& control) { control.setCardStyle(1.0F, 0.94F, true); },
        },
        ui::label({
            .out = &hintOut,
            .fontSize = Style::fontSizeCaption,
            .color = colorSpecFromRole(ColorRole::OnSurface),
        })
    );
  }

} // namespace capture
