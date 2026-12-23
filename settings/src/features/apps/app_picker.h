#pragma once

#include "app/page_host.h"
#include "features/apps/associations.h"
#include "render/scene/node.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

class Flex;

namespace pollen {
  // The view that chooses the default application for a kind of file or link.
  class AppPicker {
  public:
    using Icon = std::function<std::unique_ptr<Node>(const apps::Application&, float size)>;
    // `changed` runs when the view opens or closes.
    AppPicker(PageHost page, Icon icon, std::function<void()> changed);

    bool isOpen() const { return m_selection.has_value(); }
    // `key` is the setting the choice belongs to, empty for a file type.
    void open(std::string key, std::string title, Association target);
    // Returns to the setting the view was opened from.
    void cancel();
    // Forgets the choice because another page opens.
    void reset() { m_selection.reset(); }
    void build(Flex& content);

  private:
    PageHost m_page;
    Icon m_icon;
    std::function<void()> m_changed;
    std::optional<apps::Selection> m_selection;
  };
} // namespace pollen
