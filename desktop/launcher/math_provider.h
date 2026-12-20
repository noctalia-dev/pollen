#pragma once

#include "core/inotify/inotify.h"
#include "launcher/launcher_provider.h"

#include <filesystem>
#include <memory>
#include <optional>

class CalcEngine;
class ClipboardService;
class ConfigService;
class HttpClient;

class MathProvider : public LauncherProvider {
public:
  MathProvider(ClipboardService* clipboard, ConfigService* config, HttpClient* httpClient);
  ~MathProvider() override;

  std::string_view defaultPrefix() const override { return "calc"; }
  bool defaultIncludeInGlobalSearch() const override { return true; }
  std::string_view id() const override { return "Calculator"; }
  std::string displayName() const override;
  std::string_view defaultGlyphName() const override { return "calculator"; }
  bool supportsGrid() const override { return false; }
  bool supportsAutoPaste() const override { return true; }

  void initialize() override;
  void onLauncherOpened() override;
  void reset() override;

  std::vector<LauncherResult> query(std::string_view text) const override;
  std::vector<LauncherResult> queryPrefixed(std::string_view text) const override;

  bool activate(const LauncherResult& result) override;

private:
  std::vector<LauncherResult> evaluate(std::string_view text) const;

  // The engine, built on first use and freed with libpollen-calc.so when the launcher closes: libqalculate's code,
  // global state and unit and currency definitions take several MB, which a session that is not calculating does
  // not need. Loading and building takes about 30 ms. Null when the module cannot be loaded.
  CalcEngine* engine() const;

  // Replace m_engine with a fresh one, reading the current user definitions.
  void rebuildEngine() const;

  // Start watching the user definitions directory if it exists. Returns whether a watch was added.
  bool watchDefinitionsDir();

  // Download fresh exchange rates over the async HTTP client, gated on
  // shell.launcher.fetch_exchange_rates and shell.offline_mode. Runs once per process.
  void refreshExchangeRates() const;

  ClipboardService* m_clipboard = nullptr;
  ConfigService* m_config = nullptr;
  HttpClient* m_httpClient = nullptr;
  struct ModuleCloser {
    void operator()(void* handle) const;
  };
  // Declared before m_engine so the engine is destroyed before its code is unloaded.
  mutable std::unique_ptr<void, ModuleCloser> m_module;
  mutable std::unique_ptr<CalcEngine> m_engine;
  mutable bool m_exchangeRatesRequested = false;
  std::filesystem::path m_definitionsDir;
  Inotify m_inotify;
  std::optional<int> m_definitionsWatcher;
};
