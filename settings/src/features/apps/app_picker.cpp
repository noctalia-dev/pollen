#include "features/apps/app_picker.h"

#include "app/toast.h"
#include "ui/action_overlay.h"
#include "ui/ui_parts.h"

#include <algorithm>

namespace pollen {
  using namespace parts;

  AppPicker::AppPicker(PageHost page, Icon icon, std::function<void()> changed)
      : m_page(std::move(page)), m_icon(std::move(icon)), m_changed(std::move(changed)) {}

  void AppPicker::open(std::string key, std::string title, Association target) {
    m_selection.emplace(std::move(key), std::move(title), std::move(target));
    m_page.navigation.clearHighlight();
    m_page.toast.clear();
    m_changed();
  }

  void AppPicker::cancel() {
    m_page.navigation.setHighlight(m_selection->key);
    m_selection.reset();
    m_changed();
  }

  void AppPicker::build(Flex& content) {
    auto& picker = *m_selection;
    const auto* old = std::get_if<apps::Application>(&picker.previous);
    content.addChild(pageHeading(
        i18n::tr("settings.apps.choose-one"), picker.title, picker.key.empty() ? "" : setting(picker.key).description()
    ));
    if (!old || !std::ranges::contains(picker.choices, old->id, &apps::Application::id)) {
      content.addChild(text(
          i18n::tr("settings.apps.current-value", "name", apps::displayName(picker.previous)), Style::fontSizeBody,
          ColorRole::OnSurfaceVariant
      ));
    }
    if (picker.choices.empty()) {
      content.addChild(infoBox(i18n::tr("settings.apps.empty")));
    }
    for (const auto& app : picker.choices) {
      auto tile = row(Style::spaceMd);
      tile->setPadding(Style::spaceMd);
      tile->setStyleRadius(Style::radiusXl);
      tile->addChild(m_icon(app, 32));
      auto name = text(app.name, Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
      name->setEllipsize(TextEllipsize::End);
      const bool chosen = app.id == picker.candidate;
      auto radio = icon(chosen ? "circle-check-filled" : "circle", Style::fontSizeHeader * 1.1F);
      ActionOverlayOptions options{
          .chosen = chosen, .style = kCardStyle, .parts = {{name.get()}, {radio.get(), ColorRole::OnSurfaceVariant}}
      };
      auto copy = column(Style::spaceXs);
      copy->setFlexGrow(1);
      copy->addChild(std::move(name));
      if (std::ranges::count(picker.choices, app.name, &apps::Application::name) > 1) {
        auto id = text(app.id, Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
        id->setEllipsize(TextEllipsize::End);
        options.parts.push_back({id.get(), ColorRole::OnSurfaceVariant});
        copy->addChild(std::move(id));
      }
      tile->addChild(std::move(copy));
      if (old && old->id == app.id) {
        auto current = text(i18n::tr("settings.apps.current"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
        options.parts.push_back({current.get(), ColorRole::OnSurfaceVariant});
        tile->addChild(std::move(current));
      }
      tile->addChild(std::move(radio));
      auto item = ui::actionItem(
          std::move(tile),
          [this, id = app.id] {
            m_selection->candidate = id;
            m_page.requestBody(true);
          },
          std::move(options)
      );
      item->setTooltip(app.id);
      item->setTabFocusKey(app.id);
      content.addChild(std::move(item));
    }
    auto actions = row(Style::spaceSm);
    actions->addChild(ui::spacer());
    actions->addChild(
        button(i18n::tr("common.cancel"), "x", [this] { cancel(); }, ButtonVariant::Outline, Style::controlHeight)
    );
    auto confirm = button(
        i18n::tr("settings.apps.set-default"), "check",
        [this] {
          auto& selection = *m_selection;
          if (auto result = apps::setDefault(selection.target, selection.candidate); !result) {
            const auto* key = result.error() == apps::Error::Unavailable ? "settings.apps.unavailable"
                : result.error() == apps::Error::NotApplied              ? "settings.apps.not-applied"
                                                                         : "settings.apps.failed";
            selection.refresh();
            m_page.requestBody(true);
            m_page.toast.show(i18n::tr(key), Notice::Error);
            return;
          }
          const auto chosen = std::ranges::find(selection.choices, selection.candidate, &apps::Application::id);
          const auto name = chosen != selection.choices.end() ? chosen->name : selection.candidate;
          cancel();
          m_page.toast.show(i18n::tr("settings.apps.changed", "name", name), Notice::Success);
        },
        ButtonVariant::Primary, Style::controlHeight
    );
    confirm->setEnabled(!picker.candidate.empty() && (!old || picker.candidate != old->id));
    actions->addChild(std::move(confirm));
    content.addChild(std::move(actions));
  }
} // namespace pollen
