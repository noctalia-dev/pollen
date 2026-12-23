#include "features/apps/startup_view.h"

#include "ui/controls/input.h"
#include "ui/controls/list_drag.h"
#include "ui/ui_parts.h"

#include <glib.h>

namespace pollen::startup {
  using namespace parts;

  void addControls(Flex& block, const StringList& commands, const Actions& actions) {
    if (commands.empty()) {
      block.addChild(text(i18n::tr("settings.startup.empty"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
    } else {
      const Picker installed;
      const auto items = std::make_shared<StringList>(commands);
      const auto move = [items, change = actions.change](std::size_t from, std::size_t insertion) {
        if (moveListItem(*items, from, insertion)) {
          change(*items);
        }
      };
      auto list = column(Style::spaceXs);
      Box* indicator = nullptr;
      list->addChild(makeListDropIndicator(1, &indicator));
      auto rows = std::make_shared<std::vector<Flex*>>();
      for (std::size_t i = 0; i < commands.size(); ++i) {
        const auto& command = commands[i];
        const auto* app = installed.application(command);
        auto line = row(Style::spaceXs);
        if (commands.size() > 1) {
          line->addChild(
              makeListDragHandle(*line, *list, *indicator, rows, i, 1, i18n::tr("settings.controls.reorder"), move)
          );
        }
        line->addChild(app ? actions.icon(*app) : icon("terminal-2", 24, ColorRole::OnSurfaceVariant));
        const auto duplicate = app
            && std::ranges::count(
                   installed.choices, app->name, [](const Choice& c) -> const auto& { return c.app.name; }
               ) > 1;
        auto label = text(app ? app->name : command, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Normal, 2);
        label->setEllipsize(TextEllipsize::End);
        auto copy = column(Style::spaceXs);
        copy->setFlexGrow(1);
        copy->addChild(std::move(label));
        if (duplicate) {
          auto id = text(app->id, Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
          id->setEllipsize(TextEllipsize::End);
          copy->addChild(std::move(id));
        }
        line->addChild(std::move(copy));
        const auto action = [&](const char* glyph, const char* tip, std::function<void()> run, bool enabled = true) {
          auto control = button({}, glyph, std::move(run), ButtonVariant::Ghost, Style::controlHeightSm);
          control->inputArea()->setTabFocusKey("startup." + std::to_string(i) + "." + glyph);
          control->setTooltip(i18n::tr(tip));
          control->setEnabled(enabled);
          line->addChild(std::move(control));
        };
        if (commands.size() > 1) {
          action("arrow-up", "settings.collections.move-up", [move, i] { move(i, i - 1); }, i > 0);
          action(
              "arrow-down", "settings.collections.move-down", [move, i] { move(i, i + 2); }, i + 1 < commands.size()
          );
        }
        action("pencil", "settings.startup.edit-command", [edit = actions.edit, i, command] { edit({i, command}); });
        action("trash", "settings.startup.remove", [items, change = actions.change, i] {
          if (i < items->size()) {
            items->erase(items->begin() + static_cast<std::ptrdiff_t>(i));
            change(*items);
          }
        });
        rows->push_back(line.get());
        list->addChild(std::move(line));
      }
      block.addChild(std::move(list));
    }

    auto buttons = ui::row({.align = FlexAlign::Center, .wrap = true, .gap = Style::spaceSm, .fillWidth = true});
    g_autofree char* gio = g_find_program_in_path("gio");
    auto add = addButton(i18n::tr("settings.controls.add-app"), actions.pick);
    add->inputArea()->setTabFocusKey("startup.app");
    add->setEnabled(gio != nullptr);
    buttons->addChild(std::move(add));
    auto custom = addButton(i18n::tr("settings.startup.add-command"), [edit = actions.edit] { edit({}); });
    custom->inputArea()->setTabFocusKey("startup.command");
    buttons->addChild(std::move(custom));
    block.addChild(std::move(buttons));
    if (!gio) {
      block.addChild(infoBox(i18n::tr("settings.startup.no-gio")));
    }
  }

  void
  buildEditor(Flex& body, Flex& footer, Command& command, std::function<void()> submit, std::function<void()> cancel) {
    auto save =
        button(i18n::tr(command.index ? "common.apply" : "common.add"), "check", submit, ButtonVariant::Primary);
    save->setEnabled(command.valid());
    body.addChild(text(
        i18n::tr("settings.startup.command-hint"), Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal,
        0
    ));
    body.addChild(
        ui::input({
            .value = command.text,
            .placeholder = i18n::tr("settings.startup.command"),
            .height = 110,
            .onChange =
                [&command, control = save.get()](const std::string& value) {
                  command.text = value;
                  control->setEnabled(command.valid());
                },
            .onSubmit = [submit = std::move(submit)](const auto&) { submit(); },
            .configure =
                [](Input& input) {
                  input.setMultiline(true);
                  input.inputArea()->setTabFocusKey(kAutostart);
                },
        })
    );
    footer.addChild(ui::spacer());
    footer.addChild(button(i18n::tr("common.cancel"), {}, std::move(cancel), ButtonVariant::Outline));
    footer.addChild(std::move(save));
  }
} // namespace pollen::startup
