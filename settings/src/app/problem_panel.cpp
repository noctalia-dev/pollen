#include "app/problem_panel.h"

#include "ui/ui_parts.h"
#include "util/string_utils.h"

namespace pollen {
  using namespace parts;

  std::unique_ptr<Flex> problemPanel(const std::vector<ConfigSync::Problem>& problems, float width) {
    const auto ink = colorSpecFromRole(ColorRole::OnErrorContainer);
    auto panel = ui::column({
        .align = FlexAlign::Stretch,
        .paddingV = Style::spaceXs,
        .paddingH = Style::spaceMd,
        .fill = colorSpecFromRole(ColorRole::ErrorContainer),
        .styleRadius = Style::radiusLg,
        .width = width,
    });
    for (const auto& problem : problems) {
      // Rows grow with wrapped text instead of truncating it; 40 px keeps one-line rows aligned with the buttons.
      auto line =
          ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm, .paddingV = Style::spaceXs, .minHeight = 40});
      line->addChild(ui::glyph({.glyph = "alert-circle", .glyphSize = Style::fontSizeTitle, .color = ink}));
      auto copy = ui::column({.align = FlexAlign::Stretch, .flexGrow = 1});
      auto message = ui::label({
          .text = StringUtils::inlineCodeMarkup(problem.message),
          .font = {.size = Style::fontSizeCaption, .weight = FontWeight::Medium},
          .color = ink,
          .maxLines = 3,
      });
      message->setUseMarkup(true);
      copy->addChild(std::move(message));
      line->addChild(std::move(copy));
      if (problem.discard) {
        line->addChild(button(
            i18n::tr("settings.window.discard"), "", problem.discard, ButtonVariant::Outline, Style::controlHeightSm
        ));
      }
      if (problem.retry) {
        line->addChild(button(
            i18n::tr("settings.window.retry"), "refresh", problem.retry, ButtonVariant::Primary, Style::controlHeightSm
        ));
      }
      panel->addChild(std::move(line));
    }
    return panel;
  }
} // namespace pollen
