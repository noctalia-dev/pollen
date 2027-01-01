#include "app/config_sync.h"

#include "app/navigation.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "features/login/display_sync.h"
#include "i18n/i18n.h"
#include "ipc/lock.h"
#include "pollen-desktop-ipc/login.h"

#include <algorithm>
#include <chrono>

namespace pollen {
  ConfigSync::ConfigSync(ConfigSyncHost host) : m_host(std::move(host)) {}

  void ConfigSync::start() {
    sync(Backend::Umbriel, Operation::Load);
    sync(Backend::Desktop, Operation::Load);
    m_events.start(desktop::ipc::socketPath());
  }

  void ConfigSync::reconnect() {
    if (!m_events.connected()) {
      m_events.start(desktop::ipc::socketPath());
    }
  }

  void ConfigSync::processEvents() {
    auto changes = m_events.drain();
    if (!changes.palette.is_null() && changes.palette != m_desktop.palette()) {
      m_desktop.setPalette(std::move(changes.palette));
      m_host.paletteChanged();
      // An older in-flight snapshot must not restore the previous palette.
      changes.config |= m_refresh && m_desktopDirty;
    }
    if (changes.config) {
      desktopChanged();
    }
  }

  void ConfigSync::desktopChanged() {
    m_desktopDirty = true;
    if (m_refresh) {
      m_refresh->staleDesktop = true;
    }
    refresh(true);
  }

  void ConfigSync::umbrielChanged() {
    if (m_refresh) {
      m_refresh->staleUmbriel = true;
    }
  }

  void ConfigSync::refresh(bool desktopOnly) {
    const bool readUmbriel = !desktopOnly && m_umbrielFailure != Operation::Save;
    const bool readDesktop = (m_desktopDirty || !m_events.connected()) && m_desktopFailure != Operation::Save;
    const auto& location = m_host.navigation.location();
    const bool readInputs = location.domain == page(desktop::ipc::recording::page).domain
        && location.page.empty()
        && m_host.navigation.query().empty();
    const bool readStyles = location.page == "templates" && m_host.navigation.query().empty();
    // The desktop sends its templates when Settings first connects. Ask again if that request failed.
    const bool readTemplates = readStyles && m_host.model.builtinTemplates.empty();
    const bool readFeedback = location.page == "displays" && m_host.navigation.query().empty();
    if (m_refresh || (!readUmbriel && !readDesktop && !readInputs && !readStyles) || !m_host.canRefresh()) {
      return;
    }
    if (readDesktop) {
      m_desktopDirty = true;
    }
    m_refresh = std::make_shared<Refresh>();
    m_worker = std::jthread([this, pending = std::weak_ptr(m_refresh), readUmbriel, readDesktop, readInputs, readStyles,
                             readTemplates, readFeedback] {
      auto read =
          []<class Store>(const Store& store, bool enabled, auto... args) -> std::optional<typename Store::Snapshot> {
        if (enabled) {
          if (auto result = store.read(args...)) {
            return std::move(*result);
          }
        }
        return {};
      };
      std::optional<desktop::ipc::RecordingInputs> inputs;
      if (readInputs) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
        if (auto result = desktop::ipc::recordingInputs(desktop::ipc::socketPath(), deadline)) {
          inputs = std::move(*result);
        }
      }
      std::optional<desktop::ipc::gtk::Catalog> gtkThemes;
      std::optional<desktop::ipc::qt::Catalog> qtColorSchemes;
      if (readStyles) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
        if (auto result = desktop::ipc::gtkThemes(desktop::ipc::socketPath(), deadline)) {
          gtkThemes = std::move(*result);
        }
        if (auto result = desktop::ipc::qtColorSchemes(desktop::ipc::socketPath(), deadline)) {
          qtColorSchemes = std::move(*result);
        }
      }
      std::vector<Model::AppTemplate> templates;
      if (readTemplates) {
        templates = desktop::builtinTemplates(desktop::ipc::socketPath());
      }
      DeferredCall::callLater([this, pending, inputs = std::move(inputs), gtkThemes = std::move(gtkThemes),
                               qtColorSchemes = std::move(qtColorSchemes), templates = std::move(templates),
                               umbriel = read(m_umbriel, readUmbriel, readFeedback),
                               desktop = read(m_desktop, readDesktop)] mutable {
        auto refresh = pending.lock();
        if (!refresh) {
          return;
        }
        refresh->umbriel = std::move(umbriel);
        refresh->desktop = std::move(desktop);
        refresh->inputs = std::move(inputs);
        refresh->gtkThemes = std::move(gtkThemes);
        refresh->qtColorSchemes = std::move(qtColorSchemes);
        refresh->templates = std::move(templates);
        if (refresh->empty() || !m_host.canRefresh()) {
          m_refresh.reset();
          return;
        }
        m_host.refreshReady();
      });
    });
  }

  void ConfigSync::applyRefresh() {
    if (!m_refresh || m_refresh->empty()) {
      return;
    }
    // Replace controls and the model entries they reference in the same frame.
    auto refresh = std::move(m_refresh);
    if (!m_host.canRefresh()) {
      return;
    }
    auto apply = [this](auto& store, auto& snapshot, auto& failure, const char* name) {
      auto changed = store.refresh(m_host.model, std::move(*snapshot));
      if (!changed) {
        logWarn("{} refresh: {}", name, changed.error());
        return false;
      }
      const bool rebuild = *changed || failure.has_value();
      failure.reset();
      return rebuild;
    };
    const bool umbriel =
        refresh->umbriel && !refresh->staleUmbriel && apply(m_umbriel, refresh->umbriel, m_umbrielFailure, "Umbriel");
    const bool desktop =
        refresh->desktop && !refresh->staleDesktop && apply(m_desktop, refresh->desktop, m_desktopFailure, "Desktop");
    if (refresh->desktop
        && !refresh->staleDesktop
        && !m_host.model.state.pending(Storage::Desktop)
        && !m_host.model.barsPending()) {
      m_desktopDirty = false;
    }
    const bool gtkChanged = refresh->gtkThemes && !refresh->staleDesktop && *refresh->gtkThemes != m_gtkThemes;
    if (gtkChanged) {
      m_gtkThemes = std::move(*refresh->gtkThemes);
    }
    const bool qtChanged =
        refresh->qtColorSchemes && !refresh->staleDesktop && *refresh->qtColorSchemes != m_qtColorSchemes;
    if (qtChanged) {
      m_qtColorSchemes = std::move(*refresh->qtColorSchemes);
    }
    const bool inputsChanged = refresh->inputs && *refresh->inputs != m_recordingInputs;
    if (inputsChanged) {
      m_recordingInputs = std::move(*refresh->inputs);
    }
    const bool templatesFound = !refresh->templates.empty();
    if (templatesFound) {
      m_host.model.builtinTemplates = std::move(refresh->templates);
    }
    if (desktop) {
      m_host.applyEffects(Effect::Theme | Effect::Font | Effect::Language);
    } else if (umbriel || inputsChanged || gtkChanged || qtChanged || templatesFound) {
      m_host.rebuild();
    }
    if (refresh->staleDesktop && m_desktopDirty) {
      this->refresh(true);
    }
  }

  bool ConfigSync::sync(Backend backend, Operation operation) {
    const bool desktop = backend == Backend::Desktop;
    auto& failure = desktop ? m_desktopFailure : m_umbrielFailure;
    if (m_refresh) {
      (desktop ? m_refresh->staleDesktop : m_refresh->staleUmbriel) = true;
    }
    auto sync = [&](auto& store) {
      return operation == Operation::Load ? store.load(m_host.model) : store.save(m_host.model);
    };
    const auto pending = [this](const char* id) {
      const auto* field = m_host.model.state.find(id);
      return field && field->pending();
    };
    desktop::ipc::gtk::PointerChanges pointer;
    if (!desktop && operation == Operation::Save) {
      pointer = {.theme = pending("input.cursor.theme"), .size = pending("input.cursor.size")};
    }
    const bool lockOutput = !desktop && operation == Operation::Save && pending(lock::outputSetting);
    const auto result = desktop ? sync(m_desktop) : sync(m_umbriel);
    if (result && lockOutput) {
      m_loginOutput.start(
          [](GCancellable* cancel) {
            return login::request(login::status, nullptr, cancel) != login::State::Mine
                || login::syncLockOutput(cancel);
          },
          [](bool ok) {
            if (!ok) {
              logWarn("Could not update the preferred login display");
            }
          }
      );
    }
    if (result && (pointer.theme || pointer.size)) {
      m_loginPointer.start(
          [](GCancellable* cancel) {
            return login::request(login::status, nullptr, cancel) != login::State::Mine || login::syncPointer(cancel);
          },
          [](bool ok) {
            if (!ok) {
              logWarn("Could not update the login pointer");
            }
          }
      );
      const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
      if (auto synced = desktop::ipc::syncPointer(desktop::ipc::socketPath(), pointer, deadline); !synced) {
        logWarn("Umbriel saved the pointer settings but application synchronization failed: {}", synced.error());
      }
    }
    if (!desktop) {
      m_umbrielOutdated = !result && result.error().contains("unknown command: config-");
    }
    const bool retry = failure.has_value();
    if (!result) {
      logError("{} settings: {}", desktop ? "Desktop" : "Umbriel", result.error());
      // A failed Discard must not let the next refresh overwrite unsaved edits.
      if (failure != Operation::Save) {
        failure = operation;
      }
      m_host.failed();
    } else {
      failure.reset();
    }
    if (desktop && operation == Operation::Load) {
      m_host.applyEffects(Effect::Theme | Effect::Font | Effect::Language);
    } else if (!result || retry) {
      m_host.rebuild();
    }
    if (desktop && result && operation == Operation::Save) {
      m_host.desktopSaved();
    }
    return result.has_value();
  }

  std::vector<ConfigSync::Problem> ConfigSync::problems() {
    std::vector<Problem> result;
    auto add = [&](Backend backend, Operation operation, std::string message) {
      Problem problem{std::move(message), [this, backend, operation] { sync(backend, operation); }, {}};
      if (operation == Operation::Save) {
        problem.discard = [this, backend] { sync(backend, Operation::Load); };
      }
      result.push_back(std::move(problem));
    };
    if (m_desktopFailure) {
      add(Backend::Desktop, *m_desktopFailure,
          i18n::tr(
              *m_desktopFailure == Operation::Save ? "settings.window.desktop-save-failed"
                                                   : "settings.window.desktop-load-failed"
          ));
    }
    if (m_umbrielFailure == Operation::Save) {
      // Only show translated validation messages. Keep raw IPC errors in the log.
      auto valid = SettingsState::validateScratchpads(m_host.model.keybinds, m_host.model.collections);
      add(Backend::Umbriel, Operation::Save, valid ? i18n::tr("settings.window.save-failed") : valid.error());
    } else if (m_umbrielFailure) {
      add(Backend::Umbriel, Operation::Load,
          m_umbrielOutdated ? i18n::tr("settings.window.umbriel-outdated")
                            : i18n::tr("settings.window.load-failed", "path", logFilePath()));
    } else if (!m_umbriel.writable()) {
      // ${HOME} because shared systemd units expand it per user, but expand neither ~ nor ${VAR:-default}.
      result.push_back(
          {i18n::tr(
               "settings.window.enable-overrides", "command",
               R"(umbriel --overrides "${HOME}/.local/state/pollen/umbriel.toml")"
           ),
           {},
           {}}
      );
    }
    return result;
  }

  void ConfigSync::commit(const Setting& field) {
    if (m_host.model.editingRule(field)) {
      return;
    }
    m_host.edited();
    const auto* target = findPage(field.page);
    if (field.usesUmbriel() && target && target->extra != PageExtra::DisplayMap) {
      sync(Backend::Umbriel, Operation::Save);
    }
    if (field.usesDesktop()) {
      sync(Backend::Desktop, Operation::Save);
    }
    auto effects = field.effects;
    if ((target && target->rebuildOnChange)
        || m_host.model.collections.contains(field.page)
        || field.control == Control::FontFamily
        || m_host.model.hasDependents(field.id)) {
      effects |= Effect::Rebuild;
    }
    m_host.applyEffects(effects);
  }

  bool ConfigSync::canReset(const Page& p) const {
    return (canEditDesktop()
            || std::ranges::none_of(
                settings(), [&p](const Setting& field) { return field.page == p.id && field.usesDesktop(); }
            ))
        && m_host.model.changedCount(p.id) > 0;
  }

  bool ConfigSync::commitPage(const Page& current) {
    bool desktop = false, umbriel = false;
    std::uint16_t effects = Effect::Rebuild;
    for (const auto& field : settings()) {
      if (field.page == current.id) {
        desktop |= field.usesDesktop();
        umbriel |= field.usesUmbriel();
        effects |= field.effects;
      }
    }
    const bool structured = current.view == PageView::Keybinds
        || m_host.model.collections.contains(current.id)
        || current.extra == PageExtra::WorkspaceOutput;
    bool ok = true;
    if (m_umbriel.writable() && (structured || (umbriel && m_host.model.state.pending(Storage::Compositor)))) {
      ok = sync(Backend::Umbriel, Operation::Save);
    }
    if (desktop && (m_host.model.state.pending(Storage::Desktop) || m_host.model.barsPending())) {
      ok &= sync(Backend::Desktop, Operation::Save);
    }
    m_host.applyEffects(effects);
    return ok;
  }
} // namespace pollen
