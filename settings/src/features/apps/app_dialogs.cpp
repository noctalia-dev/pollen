#include "features/apps/app_dialogs.h"

#include "dialogs/dialogs.h"
#include "features/apps/startup_view.h"
#include "ui/controls/scroll_view.h"
#include "ui/ui_parts.h"

#include <ranges>

namespace pollen {
  using namespace parts;

  namespace {
    constexpr std::size_t kBatch = 32;
  }

  void apps::openTypePicker(Dialogs& dialogs, std::function<void(const std::string& type)> choose) {
    const auto picker = std::make_shared<const TypePicker>();
    const auto pick = [&dialogs, choose = std::move(choose)](const std::string& type) {
      dialogs.close();
      choose(type);
    };
    dialogs.open([picker, pick] {
      return Dialog{
          .glyph = "file",
          .title = i18n::tr("settings.apps.browse"),
          .content = OptionContent{
              .placeholder = i18n::tr("settings.apps.search"),
              .empty = i18n::tr("settings.search.empty"),
              .fill =
                  [picker, pick](Flex& list, std::string_view query, std::size_t limit) {
                    const auto matches = picker->matches(query);
                    for (const auto* type : matches | std::views::take(limit)) {
                      const auto handler = displayName(current(StringList{type->id}));
                      const auto detail = type->description.empty() ? handler : type->description + " · " + handler;
                      list.addChild(optionItem(type->id, detail, [pick, id = type->id] { pick(id); }));
                    }
                    return matches.size();
                  },
              .submit =
                  [picker, pick](std::string_view query) {
                    if (const auto matches = picker->matches(query); !matches.empty()) {
                      pick(matches.front()->id);
                    }
                  },
              .batch = kBatch,
          },
      };
    });
  }

  void startup::openAppPicker(
      Dialogs& dialogs, const StringList& exclude,
      std::function<std::unique_ptr<Node>(const apps::Application&, float size)> icon,
      std::function<void(Command)> choose
  ) {
    const auto picker = std::make_shared<const Picker>(exclude);
    const auto pick = [&dialogs, choose = std::move(choose)](const std::string& command) {
      dialogs.close();
      choose({.index = {}, .text = command});
    };
    dialogs.open([picker, pick, icon = std::move(icon)] {
      return Dialog{
          .glyph = "apps",
          .title = i18n::tr("settings.controls.add-app"),
          .content = OptionContent{
              .placeholder = i18n::tr("settings.startup.search"),
              .empty = i18n::tr("settings.search.empty"),
              .fill =
                  [picker, pick, icon](Flex& list, std::string_view query, std::size_t limit) {
                    const auto matches = picker->matches(query);
                    for (const auto* choice : matches | std::views::take(limit)) {
                      list.addChild(optionItem(
                          choice->app.name, choice->app.id, [pick, command = choice->command] { pick(command); },
                          choice->command, icon(choice->app, 28)
                      ));
                    }
                    return matches.size();
                  },
              .submit =
                  [picker, pick](std::string_view query) {
                    if (const auto matches = picker->matches(query); matches.size() == 1) {
                      pick(matches.front()->command);
                    }
                  },
              .batch = kBatch,
          },
      };
    });
  }

  void startup::openCommandEditor(Dialogs& dialogs, Command command, std::function<void(Command)> save) {
    const auto draft = std::make_shared<Command>(std::move(command));
    const auto submit = [&dialogs, draft, save = std::move(save)] {
      if (draft->valid()) {
        dialogs.close();
        save(*draft);
      }
    };
    dialogs.open(
        [&dialogs, draft, submit] {
          return Dialog{
              .glyph = "terminal-2",
              .title = i18n::tr(draft->index ? "settings.startup.edit-command" : "settings.startup.add-command"),
              .width = kFormWidth,
              .height = kFormHeight,
              .content = DraftContent{
                  .fill = [&dialogs, draft, submit](ScrollView& body, Flex& footer) {
                    buildEditor(*body.content(), footer, *draft, submit, [&dialogs] { dialogs.close(); });
                  },
              },
          };
        },
        kAutostart
    );
  }
} // namespace pollen
