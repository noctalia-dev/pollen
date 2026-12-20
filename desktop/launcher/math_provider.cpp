#include "launcher/math_provider.h"

#include "config/config_service.h"
#include "core/files/xdg_data_dirs.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "launcher/calc_engine.h"
#include "net/http_client.h"
#include "shell/wayland/clipboard_service.h"
#include "util/string_utils.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>
#include <memory>
#include <string>

namespace {

  constexpr Logger kLog("math");

  constexpr Inotify::WatchMask kDefinitionsWatchMask =
      IN_CLOSE_WRITE | IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF | IN_MOVE_SELF;

  // Cheap pre-filter: the provider participates in global search on every keystroke,
  // so reject anything without a digit to avoid evaluating plain search text
  // (e.g. "firefox"). Letters/spaces are kept so unit and currency conversions
  // like "10 cm to in" or "5 USD to EUR" still reach libqalculate.
  bool looksLikeMath(std::string_view text) {
    return std::ranges::any_of(text, [&](char c) { return c >= '0' && c <= '9'; });
  }

  bool shouldRefreshExchangeRateSource(std::string_view url) { return !url.contains("nbrb.by"); }

  // libqalculate's getLocalDataDir(), without loading libqalculate at startup to watch its definitions directory.
  std::filesystem::path qalculateLocalDataDir() {
    if (const char* dir = std::getenv("QALCULATE_USER_DIR"); dir != nullptr && dir[0] != '\0') {
      return dir;
    }
    return std::filesystem::path(xdg_paths::dataHome()) / "qalculate";
  }

} // namespace

void MathProvider::ModuleCloser::operator()(void* handle) const { ::dlclose(handle); }

MathProvider::MathProvider(ClipboardService* clipboard, ConfigService* config, HttpClient* httpClient)
    : m_clipboard(clipboard), m_config(config), m_httpClient(httpClient) {}

MathProvider::~MathProvider() = default;

std::string MathProvider::displayName() const { return i18n::tr("launcher.providers.calculator.title"); }

void MathProvider::initialize() {
  m_definitionsDir = qalculateLocalDataDir() / "definitions";
  watchDefinitionsDir();
}

CalcEngine* MathProvider::engine() const {
  if (!m_engine) {
    rebuildEngine();
    refreshExchangeRates();
  }
  return m_engine.get();
}

void MathProvider::reset() {
  if (m_module) {
    kLog.debug("unloading calculator");
  }
  m_engine.reset();
  m_module.reset();
}

void MathProvider::onLauncherOpened() {
  bool changed = false;
  bool watchLost = false;
  m_inotify.drain([&changed, &watchLost](const inotify_event* event) {
    changed = true;
    if ((event->mask & (IN_DELETE_SELF | IN_MOVE_SELF)) != 0) {
      watchLost = true;
    }
  });
  if (watchLost && m_definitionsWatcher.has_value()) {
    m_inotify.unwatch(*m_definitionsWatcher);
    m_definitionsWatcher.reset();
  }

  // No watch but the directory exists: it was created since the last open.
  if (!m_definitionsWatcher.has_value() && watchDefinitionsDir()) {
    changed = true;
  }
  // Without an engine yet there is nothing to reload: the first build reads the current definitions.
  if (!changed || !m_engine) {
    return;
  }

  kLog.debug("libqalculate user definitions changed, reloading");
  rebuildEngine();
}

void MathProvider::rebuildEngine() const {
  // Destroy the old engine first: ~Calculator clears the global CALCULATOR pointer the new one sets.
  m_engine.reset();
  if (!m_module) {
    // Found through the executable's run path: the build directory, or the private library directory once installed.
    m_module.reset(::dlopen("libpollen-calc.so", RTLD_NOW | RTLD_LOCAL));
    if (!m_module) {
      kLog.warn("calculator unavailable: {}", ::dlerror());
      return;
    }
    kLog.debug("loaded calculator");
  }
  using Create = CalcEngine* (*)();
  const auto create = reinterpret_cast<Create>(::dlsym(m_module.get(), "pollen_calc_engine_create"));
  if (create == nullptr) {
    kLog.warn("calculator unavailable: {}", ::dlerror());
    m_module.reset();
    return;
  }
  m_engine.reset(create());
}

bool MathProvider::watchDefinitionsDir() {
  std::error_code ec;
  if (!std::filesystem::is_directory(m_definitionsDir, ec)) {
    return false;
  }
  m_definitionsWatcher = m_inotify.watch(m_definitionsDir, kDefinitionsWatchMask);
  return m_definitionsWatcher.has_value();
}

void MathProvider::refreshExchangeRates() const {
  if (m_exchangeRatesRequested || m_httpClient == nullptr || m_config == nullptr || !m_engine) {
    return;
  }
  if (m_config->config().shell.offlineMode
      || !m_config->config().shell.launcher.fetchExchangeRates
      || !m_engine->canFetchExchangeRates()) {
    return;
  }
  // The engine is rebuilt per launcher session; one download per process is enough.
  m_exchangeRatesRequested = true;

  std::vector<std::pair<std::string, std::filesystem::path>> sources;
  for (auto& [url, file] : m_engine->exchangeRateSources()) {
    if (shouldRefreshExchangeRateSource(url)) {
      sources.emplace_back(std::move(url), std::filesystem::path(std::move(file)));
    }
  }
  if (sources.empty()) {
    return;
  }

  auto remaining = std::make_shared<int>(static_cast<int>(sources.size()));
  for (auto& [url, path] : sources) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    m_httpClient->download(url, path, [this, remaining](bool) {
      if (--(*remaining) == 0 && m_engine) {
        // All sources settled; reload whatever landed on disc. Without an engine the next build loads them.
        m_engine->reloadExchangeRates();
      }
    });
  }
}

std::vector<LauncherResult> MathProvider::query(std::string_view text) const {
  if (!looksLikeMath(text)) {
    return {};
  }
  return evaluate(text);
}

std::vector<LauncherResult> MathProvider::queryPrefixed(std::string_view text) const { return evaluate(text); }

std::vector<LauncherResult> MathProvider::evaluate(std::string_view text) const {
  const std::string localized = StringUtils::trim(text);
  if (localized.empty() || engine() == nullptr) {
    return {};
  }
  const auto output = m_engine->evaluate(localized);
  if (!output) {
    return {};
  }

  LauncherResult r;
  r.id = "math";
  r.title = "= " + *output;
  r.subtitle = std::string(text);
  r.glyphName = "calculator";
  r.score = 10000;

  return {std::move(r)};
}

bool MathProvider::activate(const LauncherResult& result) {
  if (result.id != "math") {
    return false;
  }

  std::string value = result.title.substr(2);
  return m_clipboard != nullptr && m_clipboard->copyText(std::move(value));
}
