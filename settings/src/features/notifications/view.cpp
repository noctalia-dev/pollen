#include "features/notifications/view.h"

#include "icons/app_identity.h"
#include "ui/controls/toggle.h"
#include "ui/ui_parts.h"

#include <format>

namespace pollen::notifications {
  std::string appLabel(const std::string& match) {
    if (!match.empty()) {
      auto entry = app_identity::findDesktopEntryExact(match, desktopEntries());
      if (entry && !entry->name.empty()) {
        return entry->name;
      }
    }
    return match;
  }

  namespace {
    using namespace parts;

    std::string scope(const Draft& draft) {
      auto app = draft.filter.match.empty() ? i18n::tr("settings.filters.any") : appLabel(draft.filter.match);
      if (draft.message.empty()) {
        return app;
      }
      return i18n::tr(
          draft.regex ? "settings.filters.match-regex" : "settings.filters.match", "app", app, "words", draft.message
      );
    }

    void addRule(
        Flex& block, Dialogs& dialogs, const std::shared_ptr<const Filters>& filters, std::size_t i,
        const Filter* original, const Save& save
    ) {
      const auto& rule = filters->at(i);
      auto line = row(Style::spaceXs);
      const auto* action = std::ranges::find_if(actions, [&rule](const Action& a) { return a.matches(rule); });
      const bool custom = action == actions.end();
      auto description = i18n::tr(custom ? "settings.filters.custom" : action->title);
      if (rule.showToast && rule.overrideDuration) {
        const auto duration = *rule.overrideDuration;
        if (duration > 0) {
          description = i18n::tr(
              "settings.filters.timed-summary", "action", description, "seconds", std::format("{:g}", duration / 1000.0)
          );
        } else if (duration == 0 && rule.allowPermanent) {
          description = i18n::tr("settings.filters.persistent-summary", "action", description);
        }
      }
      if (original) {
        description = i18n::tr("settings.filters.from-file", "action", description);
      }
      line->addChild(icon(
          custom ? "adjustments-horizontal" : action->glyph, Style::fontSizeTitle,
          rule.enabled ? ColorRole::Primary : ColorRole::OnSurfaceVariant
      ));
      auto label = column(Style::spaceXs);
      label->setFlexGrow(1);
      const auto name = scope(Draft(rule));
      auto title = text(name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::Medium);
      title->setEllipsize(TextEllipsize::End);
      title->setTooltip(name);
      label->addChild(std::move(title));
      label->addChild(text(description, Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
      line->addChild(std::move(label));
      const auto key = "filters." + rule.name + ".";
      const auto control = [&](const char* glyph, const char* tip, std::function<void()> run, bool enabled = true) {
        auto item = button({}, glyph, std::move(run), ButtonVariant::Ghost, Style::controlHeightSm);
        item->inputArea()->setTabFocusKey(key + glyph);
        item->setTooltip(i18n::tr(tip));
        item->setEnabled(enabled);
        line->addChild(std::move(item));
      };
      if (filters->size() > 1) {
        const auto move = [filters, i, save](std::size_t target) {
          auto next = *filters;
          std::swap(next.at(i), next.at(target));
          save(std::move(next));
        };
        control("arrow-up", "settings.collections.move-up", [move, i] { move(i - 1); }, i > 0);
        control("arrow-down", "settings.collections.move-down", [move, i] { move(i + 1); }, i + 1 < filters->size());
      }
      control(
          "pencil", "settings.filters.edit",
          [&dialogs, filters, i, save, duration = original ? original->overrideDuration : std::nullopt] {
            openEditor(dialogs, filters, i, save, duration);
          }
      );
      if (original) {
        control(
            "refresh", "settings.filters.restore",
            [filters, i, save, base = *original] {
              auto next = *filters;
              next[i] = base;
              save(std::move(next));
            },
            rule != *original
        );
      } else {
        control("trash", "settings.filters.remove", [filters, i, save] {
          auto next = *filters;
          next.erase(next.begin() + static_cast<std::ptrdiff_t>(i));
          save(std::move(next));
        });
      }
      auto toggle = ui::toggle({.checkedImmediate = rule.enabled, .onChange = [filters, i, save](bool enabled) {
                                  auto next = *filters;
                                  next[i].enabled = enabled;
                                  save(std::move(next));
                                }});
      toggle->setTabFocusKey(key + "enabled");
      line->addChild(std::move(toggle));
      block.addChild(std::move(line));
    }
  } // namespace

  void addControls(Flex& block, Dialogs& dialogs, const SettingsState::State& state, const Save& save) {
    auto filters = std::make_shared<const Filters>(std::get<Filters>(state.displayed));
    const auto& field = setting(kNotificationFilters);
    auto header = row();
    header->addChild(copyBlock(
        field.title(), filters->size() > 1 ? i18n::tr("settings.filters.order") : field.description(),
        Style::fontSizeBody
    ));
    auto add = addButton(i18n::tr("settings.filters.add"), [&dialogs, filters, save] {
      openEditor(dialogs, filters, filters->size(), save);
    });
    add->inputArea()->setTabFocusKey("filters.add");
    header->addChild(std::move(add));
    block.addChild(std::move(header));
    const auto* base = state.inherited ? std::get_if<Filters>(&*state.inherited) : nullptr;
    for (std::size_t i = 0; i < filters->size(); ++i) {
      const Filter* original = nullptr;
      if (base) {
        auto match = std::ranges::find(*base, filters->at(i).name, &Filter::name);
        if (match != base->end()) {
          original = &*match;
        }
      }
      addRule(block, dialogs, filters, i, original, save);
    }
  }
} // namespace pollen::notifications
