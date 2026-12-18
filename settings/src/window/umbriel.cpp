#include "controls/ui_parts.h"
#include "core/deferred_call.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "window/settings_window.h"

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
        m_surface.requestLayout();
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
    if (auto result = m_model.registry.validate(m_model.bindings, m_model.collections); !result) {
      return result.error();
    }
    return i18n::tr("settings.window.save-failed");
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
        // Keep the recovery actions visible in the window, including when there is no notification service.
        m_notifications.send(Notice::Error, i18n::tr("settings.window.title"), umbrielErrorText(operation), {});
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
    if (field.usesUmbriel() && field.page != "displays") {
      syncUmbriel(UmbrielOperation::Save);
      if (m_model.collections.contains(field.page)) {
        requestBody(true);
      }
    }
  }

  void SettingsWindow::addUmbrielError(float left, float top) {
    const auto operation = *m_umbrielFailure;
    const bool saving = operation == UmbrielOperation::Save;
    auto panel = row(10);
    panel->setSize(m_contentWidth, 74);
    panel->setPadding(8, 12);
    panel->setRadius(10);
    panel->setFill(colorSpecFromRole(ColorRole::ErrorContainer));
    panel->addChild(icon("alert-circle", 20, ColorRole::OnErrorContainer));
    auto message = text(umbrielErrorText(operation), 13, ColorRole::OnErrorContainer, FontWeight::Medium, 3);
    message->setFlexGrow(1);
    panel->addChild(std::move(message));
    if (saving) {
      panel->addChild(button(
          i18n::tr("settings.window.discard"), "", [this] { syncUmbriel(UmbrielOperation::Load); },
          ButtonVariant::Outline, 34
      ));
    }
    panel->addChild(button(
        i18n::tr("settings.window.retry"), "refresh", [this, operation] { syncUmbriel(operation); },
        ButtonVariant::Primary, 34
    ));
    place(*m_body, std::move(panel), left, top);
  }
} // namespace pollen
