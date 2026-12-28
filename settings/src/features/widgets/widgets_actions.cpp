#include "features/widgets/widget_labels.h"
#include "features/widgets/widgets_editor.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/bar.h"
#include "pollen-desktop-ipc/plugin_id.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <algorithm>
#include <set>

namespace pollen {
  using namespace parts;
  namespace {
    namespace wire = desktop::ipc::widget_actions;

    std::string gestureTitle(std::string_view gesture) {
      return i18n::tr("settings.widgets.gestures." + i18n::keySegment(gesture));
    }

    std::string_view verbOf(std::string_view action) { return action.substr(0, action.find_first_of(" \t\n\r")); }

    std::string actionTitle(const Model& model, std::string_view action) {
      action = StringUtils::trimView(action);
      if (action.empty() && desktop::ipc::isValidPluginEntryId(model.widgetType(model.selectedWidget()))) {
        return i18n::tr("settings.widgets.plugin-default");
      }
      if (action.empty() || action == wire::none) {
        return i18n::tr("settings.widgets.no-action");
      }
      const auto verb = verbOf(action);
      const auto args = StringUtils::trimView(action.substr(verb.size()));
      if (verb == wire::exec) {
        return args.empty() ? i18n::tr("settings.widgets.run-command") : std::string(args);
      }
      const auto command = model.widgetActions.commands.find(verb);
      if (command == model.widgetActions.commands.end()) {
        return std::string(action);
      }
      auto label = command->second.label;
      if (!args.empty()) {
        const auto preset = i18n::Service::instance().lookup(
            "settings.keybinds.desktop-actions." + StringUtils::replaceAll(action, " ", "-")
        );
        if (!preset.empty()) {
          return std::string(preset);
        }
        label += ": ";
        label += args;
      }
      return label;
    }

    struct ActionChoice {
      std::string value, title, detail;
    };

    // The daemon supplies both the command catalog and concrete examples such as the launcher panel.
    std::vector<ActionChoice> choices(const Model& model, const std::string& gesture, ActionTarget target) {
      const auto binding = model.mouseBinding(gesture, target);
      std::vector<ActionChoice> result{
          {{},
           i18n::tr(model.monitorScope().empty() ? "settings.keybinds.default" : "settings.controls.inherit"),
           actionTitle(model, binding.inherited)},
          {wire::none, actionTitle(model, wire::none), {}},
          {wire::exec, actionTitle(model, wire::exec), {}},
      };
      std::set<std::string_view> presets;
      for (const auto& [type, info] : model.widgetActions.types) {
        for (const auto& [key, action] : info.defaults) {
          const auto verb = verbOf(action);
          if (action != verb && model.widgetActions.commands.contains(verb)) {
            presets.insert(action);
          }
        }
      }
      for (auto action : presets) {
        result.push_back({std::string(action), actionTitle(model, action), {}});
      }
      for (const auto& [verb, command] : model.widgetActions.commands) {
        result.push_back({verb, command.label, command.description});
      }
      std::ranges::sort(result.begin() + 3, result.end(), {}, &ActionChoice::title);
      return result;
    }

    struct ActionPicker {
      WidgetsHost& host;
      std::string gesture;
      ActionTarget target;
      std::function<void()> back;
      // A refresh can select another bar while the picker is open.
      std::string bar = host.model.surfaceProfile().name, scope = host.model.monitorScope();

      void apply(std::string action) const {
        if (host.canEditDesktop()
            && bar == host.model.surfaceProfile().name
            && scope == host.model.monitorScope()
            && host.model.setMouseAction(gesture, std::move(action), target)) {
          host.saveDesktop();
          host.requestBody();
        }
        back();
      }

      void choose(const std::string& value) const {
        if (value.empty() || value == wire::none) {
          apply(value);
          return;
        }
        const auto& commands = host.model.widgetActions.commands;
        const auto command = commands.find(value);
        const bool shell = value == wire::exec;
        if (!shell && (command == commands.end() || command->second.arguments.empty())) {
          apply(value);
          return;
        }
        const bool required = shell || command->second.required;
        const auto hint = shell ? i18n::tr("settings.widgets.command-hint") : command->second.arguments;
        const auto title = actionTitle(host.model, value);
        const auto binding = host.model.mouseBinding(gesture, target);
        const auto current = StringUtils::trimView(binding.custom.empty() ? binding.inherited : binding.custom);
        auto args = std::make_shared<std::string>(
            verbOf(current) == value ? StringUtils::trimView(current.substr(value.size())) : std::string_view{}
        );
        const auto save = [picker = *this, verb = value, args, shell, required] {
          const auto text = StringUtils::trimView(*args);
          if ((required && text.empty()) || (!shell && !StringUtils::splitShellWords(text))) {
            picker.host.feedback(
                i18n::tr(shell ? "settings.widgets.empty-command" : "settings.widgets.invalid-arguments"),
                Notice::Warning
            );
            return;
          }
          picker.apply(text.empty() ? verb : verb + " " + std::string(text));
        };
        const auto cancel = [picker = *this] { picker.open(); };
        const auto* key = shell ? "settings.keybinds.command" : "settings.keybinds.arguments";
        host.dialogs.open(
            [=] {
              return Dialog{
                  .title = title,
                  .content =
                      DraftContent{
                          .fill =
                              [=](ScrollView& body, Flex& footer) {
                                textField(*body.content(), key, *args, 310, hint);
                                addSaveActions(footer, i18n::tr("common.apply"), {}, save, cancel);
                              }
                      },
                  .back = cancel,
                  .submit = save,
                  .cancel = cancel,
              };
            },
            key
        );
      }

      void open() const {
        auto options = std::make_shared<std::vector<ActionChoice>>(choices(host.model, gesture, target));
        host.dialogs.open([picker = *this, options] {
          const auto filter = [picker, options](Flex* list, std::string_view query, std::size_t limit) {
            const auto terms = StringUtils::splitWhitespace(StringUtils::normalizeForSearch(query));
            std::size_t count = 0;
            for (const auto& option : *options) {
              if (!terms.empty()) {
                const auto keywords = StringUtils::normalizeForSearch(
                    option.value.empty() ? option.title : option.title + " " + option.value + " " + option.detail
                );
                if (!std::ranges::all_of(terms, [&](const auto& term) { return keywords.contains(term); })) {
                  continue;
                }
              }
              if (!list) {
                if (!terms.empty()) {
                  picker.choose(option.value);
                }
                break;
              }
              if (count++ < limit) {
                list->addChild(optionItem(option.title, option.detail, [picker, value = option.value] {
                  picker.choose(value);
                }));
              }
            }
            return count;
          };
          return Dialog{
              .title = gestureTitle(picker.gesture),
              .content = OptionContent{
                  .placeholder = i18n::tr("settings.widgets.search-actions"),
                  .empty = i18n::tr("settings.widgets.no-actions"),
                  .fill = [filter](
                              Flex& list, std::string_view query, std::size_t limit
                          ) { return filter(&list, query, limit); },
                  .submit = [filter](std::string_view query) { filter(nullptr, query, 0); },
                  .batch = 40,
              },
              .back = picker.back,
              .cancel = picker.back,
          };
        });
      }
    };
  } // namespace

  void WidgetsEditor::addMouseActions(Flex& content, ActionTarget target, bool primaryOnly) {
    auto& model = m_host.model;
    const bool emptySpace = target == ActionTarget::EmptySpace;
    const auto type = emptySpace ? std::string{} : model.widgetType(model.selectedWidget());
    const bool editable = m_host.canEditDesktop();
    const auto add = [&](const std::string& gesture, MouseBinding binding) {
      const auto title = gestureTitle(gesture);
      const auto value = binding.custom.empty() ? binding.inherited : binding.custom;
      const auto label = actionTitle(model, value);
      if (binding.reserved || !editable) {
        content.addChild(fieldRow(title, binding.reserved ? i18n::tr("settings.widgets.reserved-action") : label));
        return;
      }
      auto line = row(Style::spaceSm);
      auto hint = displayException(model, nullptr, gesture, target);
      auto item = linkRow(
          hint.empty() ? std::unique_ptr<Node>(text(title)) : copyBlock(title, hint, Style::fontSizeBody), label,
          [this, gesture, target, emptySpace] {
            ActionPicker{
                .host = m_host,
                .gesture = gesture,
                .target = target,
                .back = [this, emptySpace] { emptySpace ? m_host.dialogs.close() : showEditor(); },
            }
                .open();
          }
      );
      item->setTooltip(label);
      item->setFlexGrow(1);
      line->addChild(std::move(item));
      if (!binding.custom.empty()) {
        line->addChild(resetButton(title, "action-" + gesture + ".reset", [this, gesture, target] {
          if (m_host.canEditDesktop() && m_host.model.setMouseAction(gesture, {}, target)) {
            m_host.saveDesktop();
            m_host.requestBody();
          }
        }));
      }
      content.addChild(std::move(line));
    };
    std::vector<const std::string*> extra;
    for (const auto& gesture : model.widgetActions.gestures) {
      if (primaryOnly != (type == "custom_button" && gesture == "left")) {
        continue;
      }
      const auto binding = model.mouseBinding(gesture, target);
      const bool main = gesture == "left"
          || gesture == "right"
          || gesture == "middle"
          || gesture == "scroll_up"
          || gesture == "scroll_down";
      if (main || !binding.custom.empty() || (!binding.inherited.empty() && binding.inherited != wire::none)) {
        add(gesture, binding);
      } else {
        extra.push_back(&gesture);
      }
    }
    if (!extra.empty()) {
      content.addChild(button(
          i18n::tr("settings.widgets.additional-buttons"), m_moreMouseActions ? "chevron-up" : "chevron-down",
          [this, emptySpace] {
            m_moreMouseActions = !m_moreMouseActions;
            emptySpace ? m_host.requestBody() : m_host.dialogs.rebuild();
          }
      ));
      if (m_moreMouseActions) {
        for (const auto* gesture : extra) {
          add(*gesture, model.mouseBinding(*gesture, target));
        }
      }
    }
  }
} // namespace pollen
