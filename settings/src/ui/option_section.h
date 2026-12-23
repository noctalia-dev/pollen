#pragma once

#include "app/navigation.h"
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
    summary->setPadding(Style::spaceSm + kSectionInset, kSectionInset, kSectionInset, kSectionInset);
    auto section = std::make_unique<Collapsible>();
    section->setFlushHeader();
    section->setHeader(std::move(heading));
    section->setSurface(card(0, 0), Style::spaceSm);
    section->setSummary(std::move(summary));
    if (more) {
      section->headerInput()->setTabFocusKey("more-" + page.id);
      auto body = column(0);
      body->setPadding(0, kSectionInset, kSectionInset, kSectionInset);
      auto populate = [rows = body.get(), more = std::move(more)] {
        if (rows->children().empty()) {
          more(*rows);
        }
      };
      section->setBody(std::move(body));
      if (navigation.isExpanded(page.id)) {
        populate();
        section->setExpandedImmediate(true);
      }
      section->setOnToggle([&navigation, &page, populate = std::move(populate),
                            onCollapse = std::move(onCollapse)](bool open) {
        navigation.setExpanded(page.id, open);
        if (open) {
          populate();
        } else if (onCollapse) {
          onCollapse();
        }
      });
    }
    content.addChild(std::move(section));
  }
} // namespace pollen::parts
