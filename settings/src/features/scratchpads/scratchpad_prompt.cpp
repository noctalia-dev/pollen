#include "features/scratchpads/scratchpad_prompt.h"

#include "dialogs/dialogs.h"
#include "ui/controls/select.h"
#include "ui/ui_parts.h"

namespace pollen {
  using namespace parts;
  using parts::text;

  void openScratchpadPrompt(Dialogs& dialogs, ScratchpadPrompt request) {
    const auto prompt = std::make_shared<const ScratchpadPrompt>(std::move(request));
    const auto selected = std::make_shared<std::size_t>(0);
    const auto build = [&dialogs, prompt, selected](Box& dialog) {
      const float width = dialog.width() - 40;
      auto body = column(Style::spaceMd);
      body->setSize(width, 0);
      body->addChild(text(prompt->message, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Normal, 3));
      body->addChild(
          ui::select(
              {.options = prompt->targets,
               .selectedIndex = *selected,
               .controlHeight = Style::controlHeight,
               .width = width,
               .height = Style::controlHeight,
               .onSelectionChanged = [selected](std::size_t i, std::string_view) { *selected = i; }}
          )
      );
      place(dialog, std::move(body), 20, 66);

      auto buttons = row(Style::spaceSm);
      buttons->setSize(width, Style::controlHeight);
      buttons->addChild(ui::spacer());
      auto cancel = button(
          i18n::tr("common.cancel"), "", [&dialogs] { dialogs.close(); }, ButtonVariant::Outline, Style::controlHeight
      );
      cancel->inputArea()->setTabFocusKey("scratchpad-cancel");
      buttons->addChild(std::move(cancel));
      buttons->addChild(button(
          prompt->confirm, "check",
          [&dialogs, prompt, selected] {
            dialogs.close();
            prompt->accept(prompt->targets.at(*selected));
          },
          ButtonVariant::Primary, Style::controlHeight
      ));
      place(dialog, std::move(buttons), 20, dialog.height() - 58);
    };
    dialogs.open(
        [build] {
          return Dialog{
              .glyph = "layers-subtract",
              .title = i18n::tr("settings.scratchpads.choose"),
              .width = 480,
              .height = 250,
              .content = FixedContent{.build = build},
          };
        },
        "scratchpad-cancel"
    );
  }
} // namespace pollen
