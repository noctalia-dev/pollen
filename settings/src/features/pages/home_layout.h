#pragma once

#include "app/page_host.h"

#include <functional>
#include <string>

class DragDropController;
class Flex;

namespace pollen {
  struct Setting;

  struct HomeLayoutHost {
    DragDropController& dragController;
    std::function<void(std::string column)> openPicker;
    std::function<bool(const Setting&)> controlEnabled;
  };

  // The two columns of the Control Center's Home page.
  class HomeLayout {
  public:
    HomeLayout(PageHost page, HomeLayoutHost host);
    // `field` stores the left column.
    void add(Flex& block, const Setting& field);

  private:
    PageHost m_page;
    HomeLayoutHost m_host;
  };
} // namespace pollen
