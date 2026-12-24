#pragma once

#include "icons/desktop_entry.h"
#include "launcher/launcher_provider.h"

#include <cstdint>
#include <memory>
#include <vector>

class ConfigService;
namespace umbriel {
  class DesktopState;
}

class AppProvider : public LauncherProvider {
public:
  explicit AppProvider(ConfigService* config, umbriel::DesktopState* platform = nullptr);
  static std::string actionResultId(std::string_view desktopEntryPath, std::string_view desktopActionId);

  std::string_view defaultPrefix() const override { return ""; }
  bool allowCustomPrefix() const override { return false; }
  std::string_view id() const override { return "Applications"; }
  std::string displayName() const override;
  std::string_view defaultGlyphName() const override { return "app-window"; }
  bool supportsGrid() const override { return true; }
  bool trackUsage() const override { return true; }

  void initialize() override;

  std::vector<LauncherCategory> categories() const override;
  std::vector<LauncherResult> query(std::string_view text) const override;

  bool activate(const LauncherResult& result) override;

private:
  void refreshEntriesIfNeeded() const;

  ConfigService* m_config = nullptr;
  umbriel::DesktopState* m_platform = nullptr;
  // Shares the desktop-entry cache's snapshot instead of copying every entry.
  mutable std::shared_ptr<const std::vector<DesktopEntry>> m_entries =
      std::make_shared<const std::vector<DesktopEntry>>();
  mutable std::uint64_t m_entriesVersion = 0;
};
