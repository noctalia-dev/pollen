#include "app/settings_window.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "ui/ui_parts.h"

namespace pollen {
  using namespace parts;

  bool SettingsWindow::canRefreshUmbriel() const {
    const auto* focus = m_dispatcher.focusedArea();
    return m_umbrielFailure != UmbrielOperation::Save
        && !pickerOpen()
        && !m_model.displayDirty()
        && !m_dispatcher.pointerCaptured()
        && !m_dropdown.isSelectDropdownOpen()
        && !(focus && focus->textInputClient());
  }

  void SettingsWindow::refreshUmbriel() {
    // Umbriel has no subscription for the config layers. Don't block input on socket reads.
    if (m_refresh || !canRefreshUmbriel()) {
      return;
    }
    m_refresh = std::make_shared<Refresh>();
    m_refreshWorker = std::jthread([this, pending = std::weak_ptr(m_refresh)] {
      auto snapshot = umbriel::Store::read();
      DeferredCall::callLater([this, pending, snapshot = std::move(snapshot)]() mutable {
        auto refresh = pending.lock();
        if (!refresh) {
          return;
        }
        if (refresh->stale || !snapshot || !canRefreshUmbriel()) {
          m_refresh.reset();
          return;
        }
        refresh->ready = std::move(*snapshot);
        m_surface.requestUpdateOnly();
      });
    });
  }

  void SettingsWindow::applyUmbrielRefresh() {
    if (!m_refresh || !m_refresh->ready) {
      return;
    }
    // Old control callbacks reference model entries. Replace them in the same frame as the data.
    auto refresh = std::move(m_refresh);
    if (refresh->stale || !canRefreshUmbriel()) {
      return;
    }
    auto changed = m_umbriel.refresh(m_model, std::move(*refresh->ready));
    if (!changed) {
      logWarn("Umbriel refresh: {}", changed.error());
    } else if (*changed) {
      m_umbrielFailure.reset();
      requestBody(true);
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

  // Each backend appends its own entries; Umbriel reports at most one.
  std::vector<SettingsWindow::Problem> SettingsWindow::problems() {
    std::vector<Problem> result;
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
    } else if (desktop::Store::isSyncedKey(field.id) && m_desktop.available()) {
      if (auto saved = m_desktop.save(m_model, field.id); !saved) {
        logError("Desktop settings save ({}): {}", field.id, saved.error());
      }
    }
  }

} // namespace pollen
