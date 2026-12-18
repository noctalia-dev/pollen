#include "app/settings_window.h"
#include "core/input/key_modifiers.h"
#include "core/log.h"
#include "i18n/i18n.h"
#include "ui/ui_parts.h"
#include "wayland/wayland_connection.h"

#include <algorithm>
#include <chrono>
#include <format>

namespace pollen {
  using namespace parts;
  using parts::text;

  void SettingsWindow::addDisplayActions(Flex& content) {
    auto panel = row(10);
    panel->setSize(m_contentWidth, 60);
    panel->setPadding(10, 12);
    panel->setRadius(10);
    panel->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
    panel->addChild(icon("device-desktop", 22));
    panel->addChild(text(i18n::tr("settings.displays.ready"), 15, ColorRole::OnSurface, FontWeight::SemiBold));
    panel->addChild(ui::spacer());
    panel->addChild(button(
        i18n::tr("settings.displays.discard"), "x",
        [this] {
          m_model.discardDisplayDraft();
          feedback(i18n::tr("settings.displays.discarded"), Notice::Success);
          requestBody(true);
        },
        ButtonVariant::Ghost, 34
    ));
    panel->addChild(button(
        i18n::tr("settings.displays.preview"), "device-desktop", [this] { previewDisplays(); }, ButtonVariant::Primary,
        34
    ));
    content.addChild(std::move(panel));
  }

  namespace {
    std::string displayCountdownText(int seconds) { return i18n::trp("settings.displays.countdown", seconds); }
  } // namespace

  void SettingsWindow::addDisplayConfirmation(Box& dialog) {
    auto message =
        text(displayCountdownText(m_display.seconds), 15, ColorRole::OnSurfaceVariant, FontWeight::Normal, 2);
    message->setMaxWidth(dialog.width() - 40);
    m_display.countdown = place(dialog, std::move(message), 20, 64);
    auto actions = row(10);
    actions->setSize(dialog.width() - 40, 38);
    actions->addChild(ui::spacer());
    auto revert = button(
        i18n::tr("settings.displays.revert"), "arrow-back-up", [this] { revertDisplays(); }, ButtonVariant::Outline, 38
    );
    revert->inputArea()->setTabFocusKey("display-revert");
    actions->addChild(std::move(revert));
    actions->addChild(
        button(i18n::tr("settings.displays.keep"), "check", [this] { keepDisplays(); }, ButtonVariant::Primary, 38)
    );
    place(dialog, std::move(actions), 20, dialog.height() - 58);
  }

  void SettingsWindow::addDisplayMap(Flex& content) {
    auto map = card(16, 12);
    auto header = row(8);
    header->addChild(text(i18n::tr("settings.displays.arrangement"), 16, ColorRole::OnSurface, FontWeight::SemiBold));
    header->addChild(ui::spacer());
    const auto selected = m_model.selectedDisplay();
    const auto layout = m_model.displayLayout();
    const bool editable = m_umbriel.writable() && !m_model.displayPreviewing();
    auto names = m_model.outputNames();
    for (std::size_t i = 0; i < names.size(); ++i) {
      names[i] = std::format("{}  ·  {}", i + 1, names[i]);
    }
    header->addChild(
        ui::select({
            .options = std::move(names),
            .selectedIndex = selected,
            .controlHeight = 34,
            .width = 180,
            .height = 34,
            .onSelectionChanged = [this](std::size_t index, std::string_view) {
              m_model.selectDisplay(index);
              requestBody(true);
            },
        })
    );
    map->addChild(std::move(header));
    auto details = row(10);
    if (editable && layout.size() > 1) {
      const bool connected = displaysConnected(layout);
      auto hint = text(
          i18n::tr(connected ? "settings.displays.instructions" : "settings.displays.gap"), 13,
          connected ? ColorRole::OnSurfaceVariant : ColorRole::Error, FontWeight::Normal, 0
      );
      hint->setFlexGrow(1);
      details->addChild(std::move(hint));
    } else {
      details->addChild(ui::spacer());
    }
    if (!layout.empty()) {
      const auto current = std::ranges::find(layout, selected, &DisplayRect::index);
      const auto initial = current != layout.end() ? std::optional(current->position) : std::nullopt;
      auto position = text("", 13, ColorRole::OnSurfaceVariant);
      auto showPosition = [label = position.get(), initial](std::optional<DisplayPosition> target) {
        const auto point = target ? target : initial;
        label->setText(point ? i18n::tr("settings.displays.position", "x", point->x, "y", point->y) : "");
      };
      showPosition(initial);
      details->addChild(std::move(position));
      map->addChild(displayMap(
          m_model, m_contentWidth - 32, editable, [this] { requestBody(true); },
          {.precise = [this] { return (m_wayland.keyboardModifiers() & KeyMod::Shift) != 0; },
           .onPosition = std::move(showPosition)}
      ));
    }
    map->addChild(std::move(details));
    content.addChild(std::move(map));
  }

  void SettingsWindow::previewDisplays() {
    using Error = umbriel::Store::PreviewError;
    if (m_umbrielFailure || pickerOpen()) {
      return;
    }
    if (m_refresh) {
      m_refresh->stale = true;
    }
    const auto timeout = m_umbriel.previewDisplays(m_model);
    if (!timeout) {
      switch (timeout.error()) {
      case Error::RuntimeConflict:
        feedback(i18n::tr("settings.displays.runtime-conflict"), Notice::Warning);
        break;
      case Error::Outdated:
        feedback(i18n::tr("settings.displays.outdated"), Notice::Warning);
        break;
      case Error::Unsupported:
        feedback(i18n::tr("settings.displays.preview-unsupported"), Notice::Warning);
        break;
      case Error::Busy:
        feedback(i18n::tr("settings.displays.preview-busy"), Notice::Warning);
        break;
      case Error::Failed:
        feedback(i18n::tr("settings.displays.preview-failed"), Notice::Error);
        break;
      }
      return;
    }
    m_modal = DisplayPreviewModal{};
    m_dispatcher.stashTabFocus();
    m_dispatcher.setFocus(nullptr);
    m_pickerFocus = "display-revert";
    m_pickerDirty = true;
    m_display.seconds = static_cast<int>(std::chrono::ceil<std::chrono::seconds>(*timeout).count());
    m_display.deadline = std::chrono::steady_clock::now() + *timeout;
    m_display.timer.startRepeating(std::chrono::seconds(1), [this] {
      m_display.seconds = static_cast<int>(
          std::chrono::ceil<std::chrono::seconds>(m_display.deadline - std::chrono::steady_clock::now()).count()
      );
      if (m_display.seconds <= 0) {
        revertDisplays(true);
      } else if (m_display.countdown) {
        m_display.countdown->setText(displayCountdownText(m_display.seconds));
        m_surface.requestLayout();
      }
    });
    requestBody(true);
  }

  void SettingsWindow::keepDisplays() {
    if (std::chrono::steady_clock::now() >= m_display.deadline) {
      revertDisplays(true);
      return;
    }
    m_display.timer.stop();
    auto result = m_umbriel.keepDisplays(m_model);
    if (!result) {
      logError("Umbriel display save: {}", result.error());
      m_model.revertDisplays();
    }
    finishDisplayPreview(
        result ? "settings.displays.kept" : "settings.window.save-failed", result ? Notice::Success : Notice::Error
    );
  }

  void SettingsWindow::finishDisplayPreview(std::string_view messageKey, Notice kind) {
    m_display.timer.stop();
    closePicker();
    if (auto result = m_umbriel.endDisplayPreview(); !result) {
      logError("Umbriel display rollback: {}", result.error());
      feedback(i18n::tr("settings.displays.rollback-failed"), Notice::Error);
    } else {
      feedback(i18n::tr(messageKey), kind);
    }
    requestBody(true);
  }

  void SettingsWindow::revertDisplays(bool timeout) {
    m_model.revertDisplays();
    finishDisplayPreview(
        timeout ? "settings.displays.timeout" : "settings.displays.restored",
        timeout ? Notice::Warning : Notice::Success
    );
  }

} // namespace pollen
