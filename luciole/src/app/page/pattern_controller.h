#pragma once

#include <string>

class NameDialog;
class PageContext;
namespace luciole {
  struct ActionRequest;
}

// Select by Pattern: the dialog that selects the files matching a name pattern.
class PatternController {
public:
  explicit PatternController(PageContext& page) : m_page(page) {}

  void open(const luciole::ActionRequest& request);

private:
  PageContext& m_page;
  NameDialog* m_editor = nullptr;
  std::string m_pattern = "*"; // The last pattern used, offered again.
};
