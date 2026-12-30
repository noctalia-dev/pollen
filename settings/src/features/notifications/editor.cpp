#include "dialogs/dialogs.h"
#include "features/notifications/view.h"
#include "pollen-desktop-ipc/client.h"
#include "ui/controls/input.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select.h"
#include "ui/controls/stepper.h"
#include "ui/controls/toggle.h"
#include "ui/ui_parts.h"
#include "util/string_utils.h"

#include <chrono>
#include <ranges>

namespace pollen::notifications {
  namespace {
    using namespace parts;
    using Senders = std::shared_ptr<const desktop::ipc::NotificationSenders>;

    Dialog recentApps(const Senders& senders, const std::function<void(const std::string&)>& choose) {
      auto matches = [senders](std::string_view query) {
        return *senders | std::views::filter([query](const auto& app) {
          return query.empty()
              || StringUtils::containsInsensitive(app.first, query)
              || StringUtils::containsInsensitive(app.second, query);
        });
      };
      return {
          .glyph = "apps",
          .title = i18n::tr("settings.filters.recent"),
          .content = OptionContent{
              .placeholder = i18n::tr("settings.filters.search"),
              .empty = i18n::tr("settings.search.empty"),
              .fill =
                  [matches, choose](Flex& list, std::string_view query, std::size_t limit) {
                    std::size_t count = 0;
                    for (const auto& [id, label] : matches(query)) {
                      if (++count > limit) {
                        break;
                      }
                      list.addChild(optionItem(label, label == id ? "" : id, [choose, id] { choose(id); }));
                    }
                    return count;
                  },
              .submit =
                  [matches, choose](std::string_view query) {
                    auto results = matches(query);
                    if (!results.empty()) {
                      choose(results.front().first);
                    }
                  },
              .batch = 32,
          },
      };
    }

    void addChoices(Flex& form, Dialogs& dialogs, const std::shared_ptr<Draft>& draft) {
      form.addChild(
          text(i18n::tr("settings.filters.action"), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium)
      );
      auto grid = column(Style::spaceSm);
      for (std::size_t first = 0; first < actions.size(); first += 2) {
        auto line = row();
        for (auto i : {first, first + 1}) {
          const auto& action = actions[i];
          auto card = choiceCard(
              action.glyph, i18n::tr(action.title), i18n::tr(action.hint), action.matches(draft->filter),
              [draft, &dialogs, &action] {
                action.apply(draft->filter);
                dialogs.rebuild(action.title);
              }
          );
          card->setFlexGrow(1);
          card->setTabFocusKey(action.title);
          line->addChild(std::move(card));
        }
        grid->addChild(std::move(line));
      }
      form.addChild(std::move(grid));
    }

    void addDuration(Flex& form, Dialogs& dialogs, const std::shared_ptr<Draft>& draft) {
      const auto timeout = draft->filter.overrideDuration;
      const bool timed = timeout.value_or(0) > 0;
      const bool persistent = timeout == 0 && draft->filter.allowPermanent;
      auto line = row();
      auto label = text(i18n::tr("settings.filters.duration"));
      label->setFlexGrow(1);
      line->addChild(std::move(label));
      if (timed) {
        // Leave fractional seconds in milliseconds so editing a different field cannot round them.
        const bool seconds = (*timeout % 1000) == 0;
        const int unit = seconds ? 1000 : 1;
        line->addChild(
            ui::stepper({
                .minValue = 1,
                .maxValue = std::max(3600000, *timeout) / unit,
                .step = 1000 / unit,
                .value = *timeout / unit,
                .valueSuffix = seconds ? " s" : " ms",
                .onValueChanged = [draft, unit](int value) {
                  draft->timedDuration = value * unit;
                  draft->filter.overrideDuration = draft->timedDuration;
                },
            })
        );
      }
      const auto* fallback = draft->inheritedDuration ? "settings.filters.inherit" : "settings.filters.app-duration";
      line->addChild(
          ui::select({
              .options =
                  StringList{
                      i18n::tr(fallback), i18n::tr("settings.filters.timed"), i18n::tr("settings.filters.persistent")
                  },
              .selectedIndex = timed ? 1U
                  : persistent       ? 2U
                                     : 0U,
              .width = 172,
              .height = Style::controlHeight,
              .onSelectionChanged = [draft, &dialogs](std::size_t choice, std::string_view) {
                if (choice == 0) {
                  draft->filter.overrideDuration = draft->inheritedDuration;
                } else if (choice == 1) {
                  draft->filter.overrideDuration = draft->timedDuration;
                } else {
                  draft->filter.overrideDuration = 0;
                  draft->filter.allowPermanent = true;
                }
                dialogs.rebuild();
              },
          })
      );
      form.addChild(std::move(line));
    }

    void addDetails(Flex& form, Dialogs& dialogs, const std::shared_ptr<Draft>& draft) {
      const auto* key = draft->expanded ? "settings.navigation.show-less" : "settings.navigation.show-more";
      auto details = column(Style::spaceSm);
      auto more = button(
          i18n::tr(key), draft->expanded ? "chevron-up" : "chevron-down",
          [draft, &dialogs] {
            draft->expanded = !draft->expanded;
            dialogs.rebuild("filters.more");
          },
          ButtonVariant::Ghost, Style::controlHeightSm
      );
      more->inputArea()->setTabFocusKey("filters.more");
      details->addChild(std::move(more));
      if (!draft->expanded) {
        form.addChild(std::move(details));
        return;
      }
      const auto option = [&](const char* title, bool& value, bool inverted = false) {
        auto line = row();
        auto label = text(i18n::tr(title));
        label->setFlexGrow(1);
        line->addChild(std::move(label));
        const auto focusKey = std::string(title) + ".toggle";
        auto control = ui::toggle({
            .checkedImmediate = inverted ? !value : value,
            .onChange = [draft, &value, &dialogs, focusKey, inverted](bool next) {
              value = inverted ? !next : next;
              dialogs.rebuild(focusKey);
            },
        });
        control->setTabFocusKey(focusKey);
        line->addChild(std::move(control));
        details->addChild(std::move(line));
      };
      option("settings.filters.popup", draft->filter.showToast);
      option("settings.filters.keep", draft->filter.saveHistory);
      if (draft->filter.showToast) {
        option("settings.filters.mute", draft->filter.playSound, /*inverted=*/true);
        option("settings.filters.allow", draft->filter.bypassDnd);
        if (!draft->filter.overrideDuration) {
          option("settings.filters.permanent", draft->filter.allowPermanent);
        }
      }
      form.addChild(std::move(details));
    }

    void addMessageField(Flex& words, const std::shared_ptr<Draft>& draft, const std::function<void()>& validate) {
      auto title = text({});
      auto line = ui::row({.align = FlexAlign::Center, .paddingH = Style::spaceXs, .styleRadius = Style::radiusMd});
      const auto focus = [frame = line.get()](bool focused) {
        frame->setFill(colorSpecFromRole(focused ? ColorRole::Surface : ColorRole::SurfaceContainer));
        frame->setBorder(
            focused ? focusRingColorSpec() : colorSpecFromRole(ColorRole::OutlineVariant),
            focused                            ? Style::focusRingWidth
                : Style::inputBordersEnabled() ? Style::borderWidth
                                               : 0.F
        );
      };
      focus(false);
      auto field = ui::input({
          .value = draft->message,
          .horizontalPadding = Style::spaceSm,
          .frameVisible = false,
          .flexGrow = 1,
          .onChange = [draft, validate](const auto& value) {
            draft->message = value;
            validate();
          },
      });
      field->inputArea()->setTabFocusKey("filters.message");
      field->setOnFocusGain([focus] { focus(true); });
      field->setOnFocusLoss([focus] { focus(false); });
      auto regex = button({}, "regex", {}, ButtonVariant::Ghost, Style::controlHeightSm);
      regex->inputArea()->setTabFocusKey("filters.regex");
      regex->setTooltip(i18n::tr("settings.filters.regex"));
      const auto update = [toggle = regex.get(), label = title.get(), input = field.get()](bool active) {
        toggle->setSelected(active);
        label->setText(i18n::tr(active ? "settings.filters.pattern" : "settings.filters.contains"));
        input->setPlaceholder(i18n::tr(active ? "settings.filters.regex-example" : "settings.filters.example"));
      };
      update(draft->regex);
      regex->setOnClick([draft, update, validate] {
        draft->regex = !draft->regex;
        update(draft->regex);
        validate();
      });
      line->addChild(std::move(field));
      line->addChild(std::move(regex));
      words.addChild(std::move(title));
      words.addChild(std::move(line));
    }

    void buildEditor(
        Flex& form, Flex& footer, Dialogs& dialogs, const std::shared_ptr<Draft>& draft,
        const std::function<void()>& submit
    ) {
      auto apply = button(
          i18n::tr(draft->filter.name.empty() ? "common.add" : "common.apply"), "check", submit, ButtonVariant::Primary
      );
      auto hint = text({}, Style::fontSizeCaption, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0);
      auto validate = [draft, control = apply.get(), label = hint.get()] {
        const auto* error = draft->error();
        control->setEnabled(!error);
        const auto* hintKey = StringUtils::isBlank(draft->filter.match) ? "settings.filters.across-apps"
            : draft->message.empty()                                    ? "settings.filters.hint"
                                                                        : "settings.filters.both";
        label->setText(i18n::tr(error ? error : hintKey));
        label->setColor(colorSpecFromRole(
            error && draft->regex && !StringUtils::isBlank(draft->message) ? ColorRole::Error
                                                                           : ColorRole::OnSurfaceVariant
        ));
      };
      validate();
      auto source = column(Style::spaceXs);
      source->addChild(text(i18n::tr("settings.filters.app")));
      auto line = row();
      auto input = ui::input({
          .value = draft->appName,
          .placeholder = i18n::tr("settings.filters.any"),
          .onChange = [draft, validate](const auto& app) {
            draft->appName = app;
            draft->filter.match = app;
            validate();
          },
      });
      input->setFlexGrow(1);
      input->inputArea()->setTabFocusKey("filters.app");
      line->addChild(std::move(input));
      auto recent = button(
          i18n::tr("settings.filters.recent"), "history",
          [&dialogs, draft, label = hint.get()] {
            auto result = desktop::ipc::notificationSenders(
                desktop::ipc::socketPath(), std::chrono::steady_clock::now() + std::chrono::milliseconds(150)
            );
            if (!result || result->empty()) {
              label->setText(i18n::tr(result ? "settings.filters.empty" : "settings.filters.unavailable"));
              label->setColor(colorSpecFromRole(ColorRole::OnSurfaceVariant));
              return;
            }
            auto senders = std::make_shared<const desktop::ipc::NotificationSenders>(std::move(*result));
            dialogs.openPicker(
                [senders, draft](const auto& finish) {
                  return recentApps(senders, [finish, draft, senders](const std::string& id) {
                    draft->filter.match = id;
                    draft->appName = senders->at(id);
                    finish();
                  });
                },
                "filters.recent"
            );
          },
          ButtonVariant::Outline
      );
      recent->inputArea()->setTabFocusKey("filters.recent");
      line->addChild(std::move(recent));
      source->addChild(std::move(line));
      form.addChild(std::move(source));
      auto words = column(Style::spaceXs);
      addMessageField(*words, draft, validate);
      words->addChild(std::move(hint));
      form.addChild(std::move(words));
      addChoices(form, dialogs, draft);
      if (draft->filter.showToast) {
        addDuration(form, dialogs, draft);
      }
      addDetails(form, dialogs, draft);
      footer.addChild(ui::spacer());
      footer.addChild(button(i18n::tr("common.cancel"), {}, [&dialogs] { dialogs.close(); }, ButtonVariant::Outline));
      footer.addChild(std::move(apply));
    }
  } // namespace

  void openEditor(
      Dialogs& dialogs, const std::shared_ptr<const Filters>& filters, std::size_t index, const Save& save,
      std::optional<int> inheritedDuration
  ) {
    auto draft = std::make_shared<Draft>(index == filters->size() ? Filter{} : filters->at(index));
    draft->appName = appLabel(draft->filter.match);
    draft->inheritedDuration = inheritedDuration;
    const auto submit = [&dialogs, draft, filters, index, save] {
      if (draft->error()) {
        return;
      }
      auto next = *filters;
      auto rule = draft->result(next);
      if (index == next.size()) {
        next.push_back(std::move(rule));
      } else {
        next[index] = std::move(rule);
      }
      dialogs.close();
      save(std::move(next));
    };
    dialogs.open(
        [&dialogs, draft, submit] {
          return Dialog{
              .glyph = "bell",
              .title = i18n::tr(draft->filter.name.empty() ? "settings.filters.add" : "settings.filters.edit"),
              .height = kFormHeight,
              .content =
                  DraftContent{
                      .fill = [&dialogs, draft, submit](
                                  ScrollView& body, Flex& footer
                              ) { buildEditor(*body.content(), footer, dialogs, draft, submit); }
                  },
              .submit = submit,
          };
        },
        "filters.app"
    );
  }
} // namespace pollen::notifications
