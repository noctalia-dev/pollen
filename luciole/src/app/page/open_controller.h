#pragma once

#include "fs/directory_entries.h"

#include <functional>
#include <utility>
#include <vector>

class PageContext;
class ProgramController;
class RecentController;
namespace luciole {
  class FileLauncher;
  class MillerColumns;
} // namespace luciole

// Opens files and folders: a folder in the view, a program after asking, anything else in its application. A file
// picker hands files to its caller instead.
class OpenController {
public:
  using Choose = std::function<void(const std::vector<luciole::DirectoryEntry>&)>;
  OpenController(
      PageContext& page, luciole::FileLauncher& launcher, luciole::MillerColumns& miller, ProgramController& programs,
      RecentController& recent
  )
      : m_page(page), m_launcher(launcher), m_miller(miller), m_programs(programs), m_recent(recent) {}

  // Receives every Open of a file picker page but a single folder.
  void setChoose(Choose choose) { m_choose = std::move(choose); }
  // True when it opened a column that should take the focus.
  bool open(const std::vector<luciole::DirectoryEntry>& targets);

private:
  void recordUse(const luciole::DirectoryEntry& file);

  PageContext& m_page;
  luciole::FileLauncher& m_launcher;
  luciole::MillerColumns& m_miller;
  ProgramController& m_programs;
  RecentController& m_recent;
  Choose m_choose;
};
