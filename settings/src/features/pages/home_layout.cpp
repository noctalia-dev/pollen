#include "app/settings_window.h"
#include "pollen-desktop-ipc/control_center.h"
#include "ui/controls/select.h"
#include "ui/ui_parts.h"

#include <algorithm>

namespace pollen {
  using namespace parts;
  using parts::text;

  void SettingsWindow::addHomeLayout(Flex& block, const Setting& field) {
    const auto& partner = setting("control_center.home_right");
    const auto& left = std::get<StringList>(m_model.get(field));
    const auto& right = std::get<StringList>(m_model.get(partner));
    const auto& catalog = m_model.homeControls;
    const auto kind = [](const Model::HomeControl& control) {
      return i18n::tr(control.tile ? "settings.control-center.tile" : "settings.control-center.card");
    };
    const auto available = [&](const Model::HomeControl& control) {
      return control.available
          && (control.id == desktop::ipc::control_center::kSpacer
              || (!std::ranges::contains(left, control.id) && !std::ranges::contains(right, control.id)));
    };
    const bool canAdd = std::ranges::any_of(catalog, available);
    const auto closePicker = [this] {
      m_listPicker.clear();
      m_newListItem.clear();
      requestBody(true);
    };
    enum class Action { Up, Down, Across, Remove, Add };
    const bool wide = m_contentWidth >= 650;
    auto layout = wide ? ui::row({.align = FlexAlign::Start, .gap = Style::spaceLg}) : column(Style::spaceLg);
    for (bool first : {true, false}) {
      const auto& side = first ? field.id : partner.id;
      const auto& items = first ? left : right;
      const auto change = [this, first, &field, &partner,
                           closePicker](Action action, const std::string& id, std::size_t index = 0) {
        auto l = std::get<StringList>(m_model.get(field));
        auto r = std::get<StringList>(m_model.get(partner));
        auto& source = first ? l : r;
        auto& other = first ? r : l;
        if (action == Action::Add) {
          source.push_back(id);
        } else {
          if (index >= source.size()
              || source[index] != id
              || (action == Action::Up && index == 0)
              || (action == Action::Down && index + 1 == source.size())) {
            closePicker();
            return;
          }
          const auto it = source.begin() + index;
          if (action == Action::Up || action == Action::Down) {
            std::iter_swap(it, action == Action::Up ? it - 1 : it + 1);
          } else {
            if (action == Action::Across) {
              other.push_back(std::move(*it));
            }
            source.erase(it);
          }
        }
        if (m_model.setHomeLayout(std::move(l), std::move(r))) {
          commitSetting(field);
        } else {
          feedback(i18n::tr("settings.controls.unavailable"), Notice::Warning);
        }
        closePicker();
      };
      auto section = column();
      if (wide) {
        section->setFlexGrow(1);
      }
      section->addChild(text(
          i18n::tr(first ? "settings.control-center.left" : "settings.control-center.right"), Style::fontSizeBody,
          ColorRole::OnSurface, FontWeight::SemiBold
      ));
      if (items.empty()) {
        section->addChild(
            text(i18n::tr("settings.control-center.empty"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
        );
      }
      for (std::size_t index = 0; index < items.size(); ++index) {
        const auto& id = items[index];
        const auto key = id == desktop::ipc::control_center::kSpacer ? side + "." + std::to_string(index) : id;
        auto line = row(Style::spaceXs);
        const auto entry = std::ranges::find(catalog, id, &Model::HomeControl::id);
        const bool known = entry != catalog.end();
        line->addChild(icon(known ? entry->icon : "puzzle", Style::fontSizeTitle));
        auto copy = column(0);
        copy->setFlexGrow(1);
        auto title = text(known ? entry->label : id);
        title->setEllipsize(TextEllipsize::End);
        copy->addChild(std::move(title));
        copy->addChild(text(
            known && entry->available ? kind(*entry) : i18n::tr("settings.control-center.unavailable"),
            Style::fontSizeCaption, ColorRole::OnSurfaceVariant
        ));
        line->addChild(std::move(copy));
        const auto actionButton = [&](Action action, const char* glyph, const char* tip, bool enabled = true) {
          auto control = button(
              {}, glyph, [change, action, id, index] { change(action, id, index); }, ButtonVariant::Ghost,
              Style::controlHeightSm
          );
          control->inputArea()->setTabFocusKey("home." + key + "." + (action == Action::Across ? "across" : glyph));
          control->setTooltip(i18n::tr(tip));
          control->setEnabled(enabled);
          line->addChild(std::move(control));
        };
        actionButton(Action::Up, "arrow-up", "settings.control-center.move-up", index > 0);
        actionButton(Action::Down, "arrow-down", "settings.control-center.move-down", index + 1 < items.size());
        actionButton(
            Action::Across, first ? "arrow-right" : "arrow-left",
            first ? "settings.control-center.move-right" : "settings.control-center.move-left"
        );
        actionButton(Action::Remove, "x", "settings.control-center.remove");
        section->addChild(std::move(line));
      }
      if (m_listPicker != side || !canAdd) {
        auto add = addButton(i18n::tr("settings.control-center.add"), [this, side] {
          m_listPicker = side;
          m_newListItem.clear();
          requestBody(true);
        });
        add->inputArea()->setTabFocusKey(side + ".add");
        add->setEnabled(canAdd);
        section->addChild(std::move(add));
      } else {
        StringList names, ids;
        for (const auto& entry : catalog) {
          if (available(entry)) {
            names.push_back(kind(entry) + " · " + entry.label);
            ids.push_back(entry.id);
          }
        }
        if (!std::ranges::contains(ids, m_newListItem)) {
          m_newListItem = ids.front();
        }
        const auto selected = static_cast<std::size_t>(std::ranges::find(ids, m_newListItem) - ids.begin());
        section->addChild(
            ui::select(
                {.options = std::move(names),
                 .selectedIndex = selected,
                 .height = Style::controlHeight,
                 .onSelectionChanged = [this, ids = std::move(ids)](std::size_t i, std::string_view) {
                   m_newListItem = ids.at(i);
                 }}
            )
        );
        auto actions = row();
        auto confirm = button(
            i18n::tr("common.add"), "plus", [this, change] { change(Action::Add, m_newListItem); },
            ButtonVariant::Primary
        );
        confirm->inputArea()->setTabFocusKey(side + ".confirm");
        actions->addChild(std::move(confirm));
        auto cancel = button(i18n::tr("common.cancel"), "x", closePicker);
        cancel->inputArea()->setTabFocusKey(side + ".cancel");
        actions->addChild(std::move(cancel));
        section->addChild(std::move(actions));
      }
      layout->addChild(std::move(section));
    }
    block.addChild(std::move(layout));
  }
} // namespace pollen
