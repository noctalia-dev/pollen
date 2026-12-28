#include "shell/clipboard/clipboard_action_button.h"

#include "ui/builders.h"
#include "ui/style.h"

#include <utility>

std::unique_ptr<Button> clipboardActionButton(
    float scale, Button** out, std::string glyph, std::string label, std::function<void()> onClick, bool iconOnly
) {
  ui::ButtonProps props{
      .out = out,
      .glyph = std::move(glyph),
      .glyphSize = Style::fontSizeHeader * scale,
      .controlHeight = Style::controlHeightSm * scale,
      .variant = ButtonVariant::Ghost,
      .paddingV = 0,
      .paddingH = (iconOnly ? Style::spaceXs : Style::spaceSm) * scale,
      .gap = Style::spaceSm * scale,
      .styleRadius = Style::radiusMd,
      .styleRadiusScale = scale,
      .onClick = std::move(onClick),
  };
  if (iconOnly) {
    props.width = Style::controlHeightSm * scale;
    props.tooltip = std::move(label);
  } else {
    props.text = std::move(label);
    props.font = TextFont{.size = Style::fontSizeBody * scale};
  }
  return ui::button(std::move(props));
}
