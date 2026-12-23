#include "app/settings_window.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "features/scratchpads/scratchpad_prompt.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/recording.h"
#include "render/animation/motion_service.h"
#include "render/render_context.h"
#include "render/text/font_family.h"
#include "ui/style.h"
#include "ui/ui_parts.h"

#include <algorithm>

namespace pollen {
  using namespace parts;

  void SettingsWindow::refreshServices() {
    if (m_discoverable && m_expandedSections.contains("bluetooth")) {
      syncDiscoverability();
    }
    if (m_calendar.pending() || calendarVisible()) {
      m_calendar.refresh();
    }
    if (isProfilePage(m_location.page) && m_query.empty() && canRefreshConfig()) {
      m_users.refresh();
    }
    if (timeVisible() && canRefreshConfig()) {
      m_time.refresh();
    }
    if (m_network.pending() || (networkVisible() && canRefreshConfig())) {
      m_network.refresh();
    }
  }

  bool SettingsWindow::networkVisible() const {
    return m_location.page == desktop::ipc::network::page && m_query.empty() && !m_appPicker;
  }

  bool SettingsWindow::calendarVisible() const {
    return !m_location.page.empty()
        && page(m_location.page).extra == PageExtra::CalendarAccounts
        && m_query.empty()
        && !m_appPicker;
  }

  void SettingsWindow::refreshBody(bool visible) {
    if (visible && !m_bodyDirty && canRefreshConfig()) {
      requestBody(true);
    }
  }

  bool SettingsWindow::canRefreshConfig() const {
    const auto* focus = m_dispatcher.focusedArea();
    return !m_dialogs.isOpen()
        && !m_colorDialog.isOpen()
        && !m_model.displayDirty()
        && !m_dispatcher.pointerCaptured()
        && !m_dropdown.isSelectDropdownOpen()
        && !(focus && focus->textInputClient());
  }

  void SettingsWindow::processDesktopEvents() {
    auto changes = m_events.drain();
    if (!changes.palette.is_null() && changes.palette != m_desktop.palette()) {
      // Repaint without replacing focused controls or touching their pending edits.
      m_desktop.setPalette(std::move(changes.palette));
      m_theme(selected(m_model, "theme.mode") == "Light", m_desktop.palette());
      m_logoDirty = true;
      if (m_location.page.empty() && m_query.empty() && canRefreshConfig()) {
        // Category banners bake the palette into a texture when the screen is built. During an edit they wait for the
        // next rebuild, which would discard a drag or unsaved text.
        requestBody(true);
      } else {
        m_surface.requestUpdateOnly();
      }
      // An older in-flight snapshot must not restore the previous palette.
      changes.config |= m_refresh && m_desktopDirty;
    }
    if (changes.config) {
      desktopChanged();
    }
  }

  void SettingsWindow::desktopChanged() {
    m_desktopDirty = true;
    if (m_refresh) {
      m_refresh->staleDesktop = true;
    }
    refreshConfig(true);
  }

  void SettingsWindow::refreshConfig(bool desktopOnly) {
    const bool readUmbriel = !desktopOnly && m_umbrielFailure != Operation::Save;
    const bool readDesktop = (m_desktopDirty || !m_events.connected()) && m_desktopFailure != Operation::Save;
    const bool readInputs =
        m_location.domain == page(desktop::ipc::recording::page).domain && m_location.page.empty() && m_query.empty();
    if (m_refresh || (!readUmbriel && !readDesktop && !readInputs) || !canRefreshConfig()) {
      return;
    }
    if (readDesktop) {
      m_desktopDirty = true;
    }
    m_refresh = std::make_shared<Refresh>();
    m_refreshWorker = std::jthread([this, pending = std::weak_ptr(m_refresh), readUmbriel, readDesktop, readInputs] {
      auto read = []<class Store>(const Store& store, bool enabled) -> std::optional<typename Store::Snapshot> {
        if (enabled) {
          if (auto result = store.read()) {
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
      DeferredCall::callLater([this, pending, inputs = std::move(inputs), umbriel = read(m_umbriel, readUmbriel),
                               desktop = read(m_desktop, readDesktop)] mutable {
        auto refresh = pending.lock();
        if (!refresh) {
          return;
        }
        if ((!umbriel && !desktop && !inputs) || !canRefreshConfig()) {
          m_refresh.reset();
          return;
        }
        refresh->umbriel = std::move(umbriel);
        refresh->desktop = std::move(desktop);
        refresh->inputs = std::move(inputs);
        m_surface.requestUpdateOnly();
      });
    });
  }

  void SettingsWindow::applyConfigRefresh() {
    if (!m_refresh || (!m_refresh->umbriel && !m_refresh->desktop && !m_refresh->inputs)) {
      return;
    }
    // Replace controls and the model entries they reference in the same frame.
    auto refresh = std::move(m_refresh);
    if (!canRefreshConfig()) {
      return;
    }
    auto apply = [this](auto& store, auto& snapshot, auto& failure, const char* name) {
      auto changed = store.refresh(m_model, std::move(*snapshot));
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
        && !m_model.state.pending(Storage::Desktop)
        && !m_model.barsPending()) {
      m_desktopDirty = false;
    }
    const bool inputsChanged = refresh->inputs && *refresh->inputs != m_recordingInputs;
    if (inputsChanged) {
      m_recordingInputs = std::move(*refresh->inputs);
    }
    if (desktop) {
      applyEffects(Effect::Theme | Effect::Font | Effect::Language);
    } else if (umbriel || inputsChanged) {
      requestBody(true);
    }
    if (refresh->staleDesktop && m_desktopDirty) {
      refreshConfig(true);
    }
  }

  bool SettingsWindow::syncConfig(Backend backend, Operation operation) {
    const bool desktop = backend == Backend::Desktop;
    auto& failure = desktop ? m_desktopFailure : m_umbrielFailure;
    if (m_refresh) {
      (desktop ? m_refresh->staleDesktop : m_refresh->staleUmbriel) = true;
    }
    auto sync = [&](auto& store) { return operation == Operation::Load ? store.load(m_model) : store.save(m_model); };
    const auto result = desktop ? sync(m_desktop) : sync(m_umbriel);
    const bool retry = failure.has_value();
    if (!result) {
      logError("{} settings: {}", desktop ? "Desktop" : "Umbriel", result.error());
      // A failed Discard must not let the next refresh overwrite unsaved edits.
      if (failure != Operation::Save) {
        failure = operation;
      }
      clearFeedback();
    } else {
      failure.reset();
    }
    if (desktop && operation == Operation::Load) {
      applyEffects(Effect::Theme | Effect::Font | Effect::Language);
    } else if ((!result || retry) && m_body) {
      requestBody(true);
    }
    if (desktop && result && operation == Operation::Save && calendarVisible()) {
      m_calendar.refresh();
    }
    return result.has_value();
  }

  std::vector<SettingsWindow::Problem> SettingsWindow::problems() {
    std::vector<Problem> result;
    auto add = [&](Backend backend, Operation operation, std::string message) {
      Problem problem{std::move(message), [this, backend, operation] { syncConfig(backend, operation); }, {}};
      if (operation == Operation::Save) {
        problem.discard = [this, backend] { syncConfig(backend, Operation::Load); };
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
      auto valid = SettingsState::validateScratchpads(m_model.keybinds, m_model.collections);
      add(Backend::Umbriel, Operation::Save, valid ? i18n::tr("settings.window.save-failed") : valid.error());
    } else if (m_umbrielFailure) {
      add(Backend::Umbriel, Operation::Load, i18n::tr("settings.window.load-failed"));
    } else if (!m_umbriel.writable()) {
      result.push_back(
          {i18n::tr(
               "settings.window.enable-overrides", "command", "umbriel --overrides ~/.local/state/pollen/umbriel.toml"
           ),
           {},
           {}}
      );
    }
    return result;
  }

  void SettingsWindow::applyEffects(std::uint16_t effects) {
    MotionService::instance().setEnabled(enabled(m_model, "shell.animation.enabled"));
    if (effects & Effect::Theme) {
      Style::setCornerRadiusScale(static_cast<float>(std::get<int>(m_model.get("shell.corner_radius_scale"))) / 100.F);
      const auto flag = [this](const char* id) { return std::get<bool>(m_model.get(id)); };
      Style::setButtonBordersEnabled(flag("shell.button_borders"));
      Style::setInputBordersEnabled(flag("shell.input_borders"));
      Style::setPopupBordersEnabled(flag("shell.popup_borders"));
      Style::setCardBordersEnabled(flag("shell.card_borders"));
      Style::setPopupShadowsEnabled(flag("shell.popup_shadows"));
      m_theme(selected(m_model, "theme.mode") == "Light", m_desktop.palette());
    }
    if (effects & Effect::Font) {
      m_render.setTextFontFamily(::text::resolveFontFamily(selected(m_model, "shell.font.family")));
      m_render.setTextScale(static_cast<float>(std::get<int>(m_model.get("shell.font.size"))) / Style::fontSizeBody);
    }
    if (effects & Effect::Language) {
      i18n::Service::instance().setLanguage(selected(m_model, "shell.lang"));
      m_surface.setTitle(i18n::tr("settings.window.title"));
    }
    if (effects & (Effect::Theme | Effect::Font | Effect::Language | Effect::Chrome)) {
      m_chromeDirty = true;
    }
    if (!m_bodyDirty && (m_chromeDirty || (effects & (Effect::Rebuild | Effect::KeybindModifier)))) {
      requestBody(true);
    }
  }

  void SettingsWindow::commitSetting(const Setting& field) {
    if (m_model.editingRule(field)) {
      return;
    }
    // Undoing an earlier reset would overwrite this edit.
    if (m_undo) {
      clearFeedback();
    }
    const auto* target = findPage(field.page);
    if (field.usesUmbriel() && target && target->extra != PageExtra::DisplayMap) {
      syncConfig(Backend::Umbriel, Operation::Save);
    }
    if (field.usesDesktop()) {
      syncConfig(Backend::Desktop, Operation::Save);
    }
    auto effects = field.effects;
    if ((target && target->rebuildOnChange)
        || m_model.collections.contains(field.page)
        || field.control == Control::FontFamily
        || m_model.hasDependents(field.id)) {
      effects |= Effect::Rebuild;
    }
    applyEffects(effects);
  }

  bool SettingsWindow::canResetPage(const Page& p) const {
    return (canEditDesktop()
            || std::ranges::none_of(
                settings(), [&p](const Setting& field) { return field.page == p.id && field.usesDesktop(); }
            ))
        && m_model.changedCount(p.id) > 0;
  }

  void SettingsWindow::resetPage(const Page& current, std::string_view target) {
    SettingsState::Edits removed;
    if (current.inlineSection()) {
      removed = m_model.state.overrides();
    }
    if (!m_model.resetPage(current.id, target, m_umbriel.writable())) {
      openScratchpadPrompt(
          m_dialogs,
          {i18n::tr("settings.scratchpads.reset"), i18n::tr("settings.window.reset-page"),
           m_model.scratchpadTargets(collectionKind(current.id) == CollectionKind::Scratchpads),
           [this, &current](std::string_view name) { resetPage(current, name); }}
      );
      return;
    }
    if (current.extra == PageExtra::DisplayMap) {
      requestBody(true);
      return;
    }
    const bool ok = commitPage(current);
    if (!ok) {
      return;
    }
    if (!current.inlineSection()) {
      feedback(i18n::tr("settings.window.reset-done"), Notice::Success);
      return;
    }
    std::erase_if(removed, [this](const auto& item) {
      return m_model.state.find(item.first)->overrideValue == item.second;
    });
    feedback(
        i18n::tr("settings.window.section-reset", "name", current.title()), Notice::Success,
        [this, &current, removed = std::move(removed)] {
          m_model.restoreOverrides(removed);
          commitPage(current);
        }
    );
  }

  bool SettingsWindow::commitPage(const Page& current) {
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
        || m_model.collections.contains(current.id)
        || current.extra == PageExtra::WorkspaceOutput;
    bool ok = true;
    if (m_umbriel.writable() && (structured || (umbriel && m_model.state.pending(Storage::Compositor)))) {
      ok = syncConfig(Backend::Umbriel, Operation::Save);
    }
    if (desktop && (m_model.state.pending(Storage::Desktop) || m_model.barsPending())) {
      ok &= syncConfig(Backend::Desktop, Operation::Save);
    }
    applyEffects(effects);
    return ok;
  }
} // namespace pollen
