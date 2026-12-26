#include "catalog/value_codec.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"
#include "welcome/window.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <ranges>
#include <sstream>
#include <xkbcommon/xkbcommon.h>

namespace pollen {
  namespace {
    using namespace parts;
    struct Layout {
      std::string label, code;
      Value value;
    };

    const auto& layoutField() { return setting("input.keyboard.layout"); }

    // Use the same rules search path as libxkbcommon, including nonstandard data prefixes.
    std::vector<Layout> installedLayouts() {
      std::vector<Layout> entries;
      const std::unique_ptr<xkb_context, decltype(&xkb_context_unref)> context(
          xkb_context_new(XKB_CONTEXT_NO_FLAGS), xkb_context_unref
      );
      if (context) {
        std::vector<std::filesystem::path> paths;
        paths.reserve(xkb_context_num_include_paths(context.get()));
        for (unsigned int i = 0; i < xkb_context_num_include_paths(context.get()); ++i) {
          paths.emplace_back(xkb_context_include_path_get(context.get(), i));
        }
        // Rules can also list placeholders such as "custom" with no installed symbols.
        const auto available = [&paths](const std::string& code) {
          return std::ranges::any_of(paths, [&](const auto& dir) {
            std::error_code error;
            return std::filesystem::is_regular_file(dir / "symbols" / code, error);
          });
        };
        for (const auto& root : paths) {
          std::ifstream rules(root / "rules/evdev.lst");
          bool layouts = false;
          for (std::string line; std::getline(rules, line);) {
            std::istringstream row(line);
            std::string code, label;
            if (!(row >> code)) {
              continue;
            }
            if (code == "!") {
              if (layouts) {
                break;
              }
              layouts = (row >> label) && label == "layout";
              continue;
            }
            if (layouts && std::getline(row >> std::ws, label) && !label.empty() && available(code)) {
              if (auto value = displayValue(layoutField(), code)) {
                entries.push_back({std::move(label), std::move(code), std::move(*value)});
              }
            }
          }
          if (!entries.empty()) {
            break;
          }
        }
      }
      if (entries.empty()) {
        for (const auto& label : layoutField().choices) {
          entries.push_back({label, {}, label});
        }
      }
      std::ranges::sort(entries, {}, &Layout::label);
      return entries;
    }

    const auto& layouts() {
      static const auto list = installedLayouts();
      return list;
    }

    Dialog picker(const Value& current, const std::function<void(Value)>& choose) {
      const auto matches = [](std::string_view query) {
        return layouts() | std::views::filter([filter = StringUtils::normalizeForSearch(query)](const Layout& entry) {
                 return filter.empty()
                     || entry.code == filter
                     || StringUtils::normalizeForSearch(entry.label).contains(filter);
               });
      };
      return {
          .glyph = "keyboard",
          .title = layoutField().title(),
          .content = OptionContent{
              .placeholder = i18n::tr("settings.welcome.layout-search"),
              .empty = i18n::tr("settings.search.empty"),
              .fill =
                  [matches, current, choose](Flex& list, std::string_view query, std::size_t limit) {
                    std::size_t count = 0;
                    for (const auto& entry : matches(query)) {
                      if (++count > limit) {
                        break;
                      }
                      auto check = icon("check", 16);
                      check->setOpacity(entry.value == current ? 1.F : 0.F);
                      list.addChild(optionItem(
                          entry.label, {}, [choose, value = entry.value] { choose(value); }, {}, std::move(check)
                      ));
                    }
                    return count;
                  },
              .submit =
                  [matches, choose](std::string_view query) {
                    auto results = matches(query);
                    if (!results.empty()) {
                      choose(results.front().value);
                    }
                  },
              .batch = 32,
          },
      };
    }
  } // namespace

  std::string WelcomeWindow::keyboardLabel() const {
    const auto& value = m_model.get(layoutField());
    const auto it = std::ranges::find(layouts(), value, &Layout::value);
    return it == layouts().end() ? std::get<std::string>(value) : it->label;
  }

  void WelcomeWindow::keyboardLayout(Flex& content, float width) {
    const auto& field = layoutField();
    auto line = fieldRow(field.title());
    auto trigger = button(
        keyboardLabel(), "search",
        [this] {
          m_dialogs.openPicker(
              [this](const std::function<void()>& close) {
                return picker(m_model.get(layoutField()), [this, close](Value value) {
                  close();
                  m_model.set(layoutField(), std::move(value));
                  rebuild();
                });
              },
              layoutField().id
          );
        },
        ButtonVariant::Outline
    );
    trigger->setMinWidth(width * .53F);
    trigger->setMaxWidth(width * .53F);
    trigger->inputArea()->setTabFocusKey(field.id);
    trigger->setEnabled(m_model.supported(field) && m_umbriel.writable());
    line->addChild(std::move(trigger));
    content.addChild(std::move(line));
  }
} // namespace pollen
