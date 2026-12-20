#include "app/settings_window.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "ui/ui_parts.h"

namespace pollen {
  using namespace parts;

  bool SettingsWindow::canRefreshConfig() const {
    const auto* focus = m_dispatcher.focusedArea();
    return m_umbrielFailure != UmbrielOperation::Save
        && !pickerOpen()
        && !m_model.displayDirty()
        && !m_dispatcher.pointerCaptured()
        && !m_dropdown.isSelectDropdownOpen()
        && !(focus && focus->textInputClient());
  }

  void SettingsWindow::refreshConfig() {
    if (m_refresh || !canRefreshConfig()) {
      return;
    }
    m_refresh = std::make_shared<Refresh>();
    m_refreshWorker = std::jthread([this, pending = std::weak_ptr(m_refresh)] {
      auto compositor = umbriel::Store::read();
      auto desktop = m_desktop.dump();
      DeferredCall::callLater([this, pending, compositor = std::move(compositor),
                               desktop = std::move(desktop)]() mutable {
        auto refresh = pending.lock();
        if (!refresh) {
          return;
        }
        if (refresh->stale || !canRefreshConfig() || (!compositor && !desktop)) {
          m_refresh.reset();
          return;
        }
        if (compositor) {
          refresh->umbriel = std::move(*compositor);
        }
        if (desktop) {
          refresh->desktop = std::move(*desktop);
        }
        m_surface.requestUpdateOnly();
      });
    });
  }

  void SettingsWindow::applyConfigRefresh() {
    if (!m_refresh || (!m_refresh->umbriel && !m_refresh->desktop)) {
      return;
    }
    // Replace controls and the model entries they reference in the same frame.
    auto refresh = std::move(m_refresh);
    if (refresh->stale || !canRefreshConfig()) {
      return;
    }
    if (refresh->umbriel) {
      auto changed = m_umbriel.refresh(m_model, std::move(*refresh->umbriel));
      if (!changed) {
        logWarn("Umbriel refresh: {}", changed.error());
      } else if (*changed) {
        m_umbrielFailure.reset();
        requestBody(true);
      }
    }
    if (refresh->desktop && !m_desktopProblem && m_desktop.refresh(m_model, std::move(*refresh->desktop))) {
      synchronizeTheme();
      changeFont();
    }
  }

  std::string SettingsWindow::umbrielErrorText(UmbrielOperation operation) const {
    if (operation == UmbrielOperation::Load) {
      return i18n::tr("settings.window.load-failed");
    }
    // Only show translated validation messages. Keep raw IPC errors in the log.
    if (auto result = m_model.registry.validate(m_model.keybinds, m_model.collections); !result) {
      return result.error();
    }
    return i18n::tr("settings.window.save-failed");
  }

  void SettingsWindow::loadDesktop() {
    if (m_refresh) {
      m_refresh->stale = true;
    }
    if (auto result = m_desktop.load(m_model); !result) {
      logWarn("Desktop settings load: {}", result.error());
      m_desktopProblem = Problem{i18n::tr("settings.window.desktop-load-failed"), [this] { loadDesktop(); }, {}};
    } else {
      m_desktopProblem.reset();
    }
    synchronizeTheme();
    changeFont();
  }

  void SettingsWindow::saveDesktop() {
    if (m_refresh) {
      m_refresh->stale = true;
    }
    if (auto result = m_desktop.save(m_model); !result) {
      logError("Desktop settings save: {}", result.error());
      m_desktopProblem = Problem{
          i18n::tr("settings.window.desktop-save-failed"), [this] { saveDesktop(); }, [this] { loadDesktop(); }
      };
    } else if (m_desktopProblem) {
      m_desktopProblem.reset();
    } else {
      return;
    }
    m_chromeDirty = true;
    requestBody(true);
  }

  // Each backend appends its own entries; Umbriel reports at most one.
  std::vector<SettingsWindow::Problem> SettingsWindow::problems() {
    std::vector<Problem> result;
    if (m_desktopProblem) {
      result.push_back(*m_desktopProblem);
    }
    if (m_umbrielFailure == UmbrielOperation::Save) {
      result.push_back(
          {umbrielErrorText(UmbrielOperation::Save), [this] { syncUmbriel(UmbrielOperation::Save); },
           [this] { syncUmbriel(UmbrielOperation::Load); }}
      );
    } else if (m_umbrielFailure == UmbrielOperation::Load) {
      result.push_back({umbrielErrorText(UmbrielOperation::Load), [this] { syncUmbriel(UmbrielOperation::Load); }, {}});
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

  bool SettingsWindow::syncUmbriel(UmbrielOperation operation) {
    if (operation == UmbrielOperation::Save && !m_umbriel.writable()) {
      return false;
    }
    if (m_refresh) {
      m_refresh->stale = true;
    }
    const auto result = operation == UmbrielOperation::Load ? m_umbriel.load(m_model) : m_umbriel.save(m_model);
    if (!result) {
      logError("Umbriel settings: {}", result.error());
      if (operation == UmbrielOperation::Save && m_umbrielFailure != operation) {
        clearFeedback();
      }
      m_umbrielFailure = operation;
      if (m_body) {
        requestBody(true);
      }
      return false;
    }
    if (m_umbrielFailure) {
      m_umbrielFailure.reset();
      requestBody(true);
    }
    return true;
  }

  void SettingsWindow::commitSetting(const Setting& field) {
    if (m_model.editingRule(field)) {
      return;
    }
    if (field.usesUmbriel() && page(field.page).extra != PageExtra::DisplayMap) {
      syncUmbriel(UmbrielOperation::Save);
      if (m_model.collections.contains(field.page)) {
        requestBody(true);
      }
    } else if (field.usesDesktop() && !m_desktopProblem) {
      saveDesktop();
    }
  }

} // namespace pollen
