#include "features/pages/home_layout.h"

#include "app/config_sync.h"
#include "pollen-desktop-ipc/control_center.h"
#include "ui/controls/drop_zone.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <format>

namespace pollen {
  using namespace parts;
  using parts::text;

  HomeLayout::HomeLayout(PageHost page, HomeLayoutHost host) : m_page(std::move(page)), m_host(std::move(host)) {}

  void HomeLayout::add(Flex& block, const Setting& field) {
    const auto& partner = setting("control_center.home_right");
    const auto& catalog = m_page.model.homeControls;
    const bool canAdd =
        std::ranges::any_of(catalog, [this](const auto& entry) { return m_page.model.canAddHomeControl(entry); });
    const bool wide = m_page.layout.width >= 650;
    const float inner = m_page.layout.width - 2 * (Style::spaceMd + 3 + Style::borderWidth);
    const float width = wide ? (inner - Style::spaceLg) / 2 : inner;
    auto layout = wide ? ui::row({.align = FlexAlign::Start, .gap = Style::spaceLg}) : column(Style::spaceLg);
    for (bool first : {true, false}) {
      const auto& side = first ? field.id : partner.id;
      const auto& items = std::get<StringList>(m_page.model.get(side));
      const ReorderLane lane{m_host.dragController, ReorderKind::Home, side, true};
      auto section = column(0);
      if (wide) {
        section->setFlexGrow(1);
      }
      auto header = row();
      header->addChild(text(
          i18n::tr(first ? "settings.control-center.left" : "settings.control-center.right"), Style::fontSizeBody,
          ColorRole::OnSurface, FontWeight::SemiBold
      ));
      header->addChild(text(std::to_string(items.size()), Style::fontSizeCaption, ColorRole::OnSurfaceVariant));
      header->addChild(ui::spacer());
      auto add = addButton(i18n::tr("settings.control-center.add"), [this, side] { m_host.openPicker(side); });
      add->inputArea()->setTabFocusKey(side + ".add");
      add->setEnabled(canAdd);
      header->addChild(std::move(add));
      section->addChild(std::move(header));
      if (items.empty()) {
        auto empty = insertionZone(lane, 0, width, Style::controlHeightLg, Style::spaceXs);
        empty->setZoneBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
        empty->setPadding(Style::spaceSm, Style::spaceMd);
        empty->addChild(
            text(i18n::tr("settings.control-center.empty"), Style::fontSizeCaption, ColorRole::OnSurfaceVariant)
        );
        section->addChild(std::move(empty));
      }
      const auto entryAt = [&](std::size_t index) {
        return std::ranges::find(catalog, items[index], &Model::HomeControl::id);
      };
      const auto tile = [&](std::size_t index) {
        const auto entry = entryAt(index);
        return entry != catalog.end() && entry->tile;
      };
      for (std::size_t i = 0; i < items.size();) {
        const bool pair = i + 1 < items.size() && tile(i) && tile(i + 1);
        auto chips = row(0);
        auto strips = column(0);
        const auto end = i + (pair ? 2 : 1);
        for (; i < end; ++i) {
          const auto& id = items[i];
          const auto entry = entryAt(i);
          const bool known = entry != catalog.end();
          const bool spacer = id == desktop::ipc::control_center::kSpacer;
          const auto key = "home." + (spacer ? side + "." + std::to_string(i) : id) + ".";
          const auto& name = known ? entry->label : id;
          const auto kind = i18n::tr(
              !known || !entry->available ? "settings.control-center.unavailable"
                  : entry->tile           ? "settings.control-center.tile"
                                          : "settings.control-center.card"
          );
          auto strip = row(Style::spaceXs);
          strip->setVisible(false);
          auto title = text(name, Style::fontSizeCaption);
          title->setFlexGrow(1);
          title->setEllipsize(TextEllipsize::End);
          strip->addChild(std::move(title));
          enum class Action { Up, Down, Across, Remove };
          const auto change = [this, first, &field, &partner, i, id](Action action) {
            if (!m_host.controlEnabled(field) || !m_host.controlEnabled(partner)) {
              return;
            }
            const auto& source = first ? field.id : partner.id;
            const auto& target = first ? partner.id : field.id;
            const auto& current = std::get<StringList>(m_page.model.get(source));
            if (i >= current.size() || current[i] != id) {
              return;
            }
            bool changed;
            if (action == Action::Remove) {
              auto left = std::get<StringList>(m_page.model.get(field));
              auto right = std::get<StringList>(m_page.model.get(partner));
              auto& list = first ? left : right;
              list.erase(list.begin() + static_cast<std::ptrdiff_t>(i));
              changed = m_page.model.setHomeLayout(std::move(left), std::move(right));
            } else if (action == Action::Across) {
              changed = m_page.model.moveHomeControl(
                  source, i, target, std::get<StringList>(m_page.model.get(target)).size()
              );
            } else {
              changed = m_page.model.moveHomeControl(source, i, source, action == Action::Up ? i - 1 : i + 2);
            }
            if (changed) {
              m_page.config.commit(field);
            }
          };
          const auto actionButton = [&](Action action, const char* glyph, const char* tip, bool enabled = true) {
            auto control =
                button({}, glyph, [change, action] { change(action); }, ButtonVariant::Ghost, Style::controlHeightSm);
            control->inputArea()->setTabFocusKey(key + (action == Action::Across ? "across" : glyph));
            control->setTooltip(i18n::tr(tip));
            control->setEnabled(enabled);
            strip->addChild(std::move(control));
          };
          actionButton(Action::Up, "arrow-up", "settings.control-center.move-up", i > 0);
          actionButton(Action::Down, "arrow-down", "settings.control-center.move-down", i + 1 < items.size());
          actionButton(
              Action::Across, first ? "arrow-right" : "arrow-left",
              first ? "settings.control-center.move-right" : "settings.control-center.move-left"
          );
          actionButton(Action::Remove, "x", "settings.control-center.remove");
          const auto toggle = [this, group = strips.get(), selected = strip.get()] {
            const bool show = !selected->visible();
            for (const auto& child : group->children()) {
              child->setVisible(show && child.get() == selected);
            }
            m_page.requestLayout();
          };
          strips->addChild(std::move(strip));
          auto more = button({}, "dots", toggle, ButtonVariant::Ghost, Style::controlHeightSm);
          more->inputArea()->setTabFocusKey(key + "actions");
          more->setTooltip(i18n::tr("settings.control-center.actions") + " · " + name);
          std::vector<std::unique_ptr<Button>> actions;
          actions.push_back(std::move(more));
          const float height = spacer ? Style::controlHeight : Style::controlHeightLg;
          chips->addChild(reorderChip(
              lane, i, pair ? width / 2 : width, pair ? height : height + 4 * Style::focusRingWidth,
              pair ? FlexDirection::Horizontal : FlexDirection::Vertical, known ? entry->icon : "puzzle",
              known && entry->available ? name : std::format("{} · {}", kind, name), std::format("{} · {}", name, kind),
              toggle, std::move(actions)
          ));
        }
        section->addChild(std::move(chips));
        section->addChild(std::move(strips));
      }
      layout->addChild(std::move(section));
    }
    block.addChild(std::move(layout));
  }
} // namespace pollen
