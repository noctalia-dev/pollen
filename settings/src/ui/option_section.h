#pragma once

#include "app/navigation.h"
#include "pollen-desktop-ipc/calendar.h"
#include "pollen-desktop-ipc/recording.h"
#include "ui/controls/collapsible.h"
#include "ui/ui_parts.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace pollen::parts {
  inline constexpr float kSectionInset = 3;

  // A single card spans the visible controls and the groups that unfold below them.
  inline void addOptionSection(
      Flex& content, Navigation& navigation, const Page& page, std::unique_ptr<Flex> heading,
      std::unique_ptr<Flex> summary, std::function<void(Flex&)> more, std::function<void()> onCollapse = {}
  ) {
    auto group = column(Style::spaceSm);
    group->addChild(std::move(heading));
    auto surface = card(kSectionInset, 0);
    surface->addChild(std::move(summary));
    if (more) {
      auto section = std::make_unique<Collapsible>();
      const bool expanded = navigation.isExpanded(page.id);
      const auto label = [&page](bool open) {
        if (open) {
          return i18n::tr("settings.navigation.show-less");
        }
        if (page.id == desktop::ipc::recording::page) {
          return i18n::tr("settings.navigation.recording-options");
        }
        if (page.id == desktop::ipc::calendar::page) {
          return i18n::tr("settings.navigation.calendar-options");
        }
        if (page.id == "notifications") {
          return i18n::tr("settings.navigation.notification-options");
        }
        if (page.extra == PageExtra::Bluetooth) {
          return i18n::tr("settings.bluetooth.paired");
        }
        return i18n::tr("settings.navigation.show-more");
      };
      auto title = text(label(expanded), Style::fontSizeBody, ColorRole::Primary);
      auto* caption = title.get();
      section->setHeader(std::move(title), true);
      section->setHeaderPadding(Style::spaceSm, Style::spaceMd);
      section->headerInput()->setTabFocusKey("more-" + page.id);
      auto body = column(0);
      auto populate = [rows = body.get(), more = std::move(more)] {
        if (rows->children().empty()) {
          more(*rows);
        }
      };
      section->setBody(std::move(body));
      if (expanded) {
        populate();
        section->setExpandedImmediate(true);
      }
      section->setOnToggle([&navigation, &page, caption, label, populate = std::move(populate),
                            onCollapse = std::move(onCollapse)](bool open) {
        caption->setText(label(open));
        navigation.setExpanded(page.id, open);
        if (open) {
          populate();
        } else if (onCollapse) {
          onCollapse();
        }
      });
      surface->addChild(std::move(section));
    }
    group->addChild(std::move(surface));
    content.addChild(std::move(group));
  }
} // namespace pollen::parts
