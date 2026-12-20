#pragma once

#include <string>
#include <string_view>

class SettingsLauncher {
public:
  SettingsLauncher() = default;
  ~SettingsLauncher();

  SettingsLauncher(const SettingsLauncher&) = delete;
  SettingsLauncher& operator=(const SettingsLauncher&) = delete;

  void open(std::string_view page = {});
  void close();
  void toggle(std::string_view page = {});
  bool isRunning();

private:
  void clear();

  int m_pidfd = -1;
  std::string m_lastPage;
};
