#pragma once

#include "app/page_host.h"

#include <cstddef>
#include <functional>
#include <string_view>

class Flex;

namespace pollen {
  struct Collection;

  // Picks, orders and removes the entries of a settings list, such as rules or scratchpads.
  class CollectionEditor {
  public:
    CollectionEditor(PageHost page, std::function<void()> closeListPicker);
    void addPicker(Flex& content, Collection& collection);
    void addEntryActions(Flex& line, Collection& collection, std::size_t index);

  private:
    // `target` takes over what refers to a removed scratchpad.
    void remove(Collection& collection, std::string_view target = {});

    PageHost m_page;
    std::function<void()> m_closeListPicker;
  };
} // namespace pollen
