#pragma once

#include "app/page_host.h"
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

  struct SectionExpansion {
    std::string id;
    bool always; // Shows everything, without a header to fold it.
    bool expanded;
    std::function<void(bool)> onToggle;
    std::string label = i18n::tr("settings.navigation.show-more");
  };

  // A single card spans the visible controls and the groups that unfold below them.
  inline void addOptionCard(
      Flex& content, std::unique_ptr<Flex> heading, std::unique_ptr<Flex> summary, std::function<void(Flex&)> more,
      SectionExpansion expansion
  ) {
    auto group = column(Style::spaceSm);
    group->addChild(std::move(heading));
    auto surface = card(kSectionInset, 0);
    surface->addChild(std::move(summary));
    if (more && expansion.always) {
      more(*surface);
    } else if (more) {
      auto section = std::make_unique<Collapsible>();
      const auto label = [moreLabel = std::move(expansion.label)](bool open) {
        return open ? i18n::tr("settings.navigation.show-less") : moreLabel;
      };
      auto title = text(label(expansion.expanded), Style::fontSizeBody, ColorRole::Primary);
      auto* caption = title.get();
      section->setHeader(std::move(title), true);
      section->setHeaderPadding(Style::spaceSm, Style::spaceMd);
      section->headerInput()->setTabFocusKey("more-" + expansion.id);
      auto body = column(0);
      auto populate = [rows = body.get(), more = std::move(more)] {
        if (rows->children().empty()) {
          more(*rows);
        }
      };
      section->setBody(std::move(body));
      if (expansion.expanded) {
        populate();
        section->setExpandedImmediate(true);
      }
      section->setOnToggle([caption, label, populate = std::move(populate),
                            onToggle = std::move(expansion.onToggle)](bool open) {
        caption->setText(label(open));
        if (open) {
          populate();
        }
        onToggle(open);
      });
      surface->addChild(std::move(section));
    }
    group->addChild(std::move(surface));
    content.addChild(std::move(group));
  }

  inline void addOptionSection(
      Flex& content, const PageHost& host, const Page& page, std::unique_ptr<Flex> heading,
      std::unique_ptr<Flex> summary, std::function<void(Flex&)> more, std::function<void()> onCollapse = {}
  ) {
    auto& navigation = host.navigation;
    SectionExpansion expansion{
        .id = page.id,
        .always = alwaysExpanded(host.model),
        .expanded = navigation.isExpanded(page.id),
        .onToggle = [&navigation, &page, onCollapse = std::move(onCollapse)](bool open) {
          navigation.setExpanded(page.id, open);
          if (!open && onCollapse) {
            onCollapse();
          }
        },
    };
    if (page.id == desktop::ipc::recording::page) {
      expansion.label = i18n::tr("settings.navigation.recording-options");
    } else if (page.id == desktop::ipc::calendar::page) {
      expansion.label = i18n::tr("settings.navigation.calendar-options");
    } else if (page.id == "notifications") {
      expansion.label = i18n::tr("settings.navigation.notification-options");
    } else if (page.extra == PageExtra::Bluetooth) {
      expansion.label = i18n::tr("settings.bluetooth.paired");
    }
    addOptionCard(content, std::move(heading), std::move(summary), std::move(more), std::move(expansion));
  }
} // namespace pollen::parts
