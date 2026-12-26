#pragma once

#include <string>
#include <string_view>

class ConfigService;

class SettingsLauncher {
public:
  SettingsLauncher() = default;
  ~SettingsLauncher();

  SettingsLauncher(const SettingsLauncher&) = delete;
  SettingsLauncher& operator=(const SettingsLauncher&) = delete;

  static void prepareWelcome(ConfigService& config);
  static void openWelcome(ConfigService& config);
  static bool dismissWelcome(ConfigService& config);

  // pollen-settings is single-instance: launching it again raises the open window on `page`.
  void open(std::string_view page, const std::string& activationToken);
  void close();
  bool isRunning();

private:
  void clear();

  int m_pidfd = -1;
};
