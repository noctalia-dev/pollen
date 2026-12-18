#include "controls/ui_parts.h"
#include "i18n/i18n.h"
#include "window/settings_window.h"

#include <algorithm>
#include <chrono>
#include <format>

namespace pollen {
  using namespace parts;
  using parts::text;
  void SettingsWindow::addDisplayActions(Flex& content) {
    if (!m_model.displayDirty() && !m_model.displayPreviewing()) {
      return;
    }
    auto panel = card(12, 8);
    panel->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
    auto line = row(12);
    line->addChild(icon("device-desktop", 22));
    auto copy = column(4);
    copy->setFlexGrow(1);
    if (m_model.displayPreviewing()) {
      copy->addChild(
          text(i18n::tr("settings.displays.keep-question"), 15, ColorRole::OnSurface, FontWeight::SemiBold, 0)
      );
      auto label = text(
          i18n::trp("settings.displays.countdown", m_seconds), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0
      );
      m_countdown = label.get();
      copy->addChild(std::move(label));
    } else {
      copy->addChild(text(i18n::tr("settings.displays.ready"), 15, ColorRole::OnSurface, FontWeight::SemiBold, 0));
      copy->addChild(
          text(i18n::tr("settings.displays.review"), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 0)
      );
    }
    line->addChild(std::move(copy));
    auto actions = row(6);
    if (m_model.displayPreviewing()) {
      actions->addChild(button(
          i18n::tr("settings.displays.revert"), "arrow-back-up", [this] { revertDisplays(); }, ButtonVariant::Outline,
          34
      ));
      actions->addChild(
          button(i18n::tr("settings.displays.keep"), "check", [this] { keepDisplays(); }, ButtonVariant::Primary, 34)
      );
    } else {
      actions->addChild(button(
          i18n::tr("settings.displays.discard"), "x",
          [this] {
            m_model.discardDisplayDraft();
            feedback(i18n::tr("settings.displays.discarded"), Notice::Success);
            requestBody(true);
          },
          ButtonVariant::Ghost, 34
      ));
      actions->addChild(button(
          i18n::tr("settings.displays.preview"), "device-desktop", [this] { previewDisplays(); },
          ButtonVariant::Primary, 34
      ));
    }
    panel->addChild(std::move(line));
    panel->addChild(std::move(actions));
    content.addChild(std::move(panel));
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
    if (!layout.empty()) {
      map->addChild(displayMap(m_model, m_contentWidth - 32, editable, [this] { requestBody(true); }));
    }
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
    if (const auto current = std::ranges::find(layout, selected, &DisplayRect::index); current != layout.end()) {
      details->addChild(text(
          i18n::tr("settings.displays.position", "x", current->position.x, "y", current->position.y), 13,
          ColorRole::OnSurfaceVariant
      ));
    }
    map->addChild(std::move(details));
    content.addChild(std::move(map));
  }
  void SettingsWindow::previewDisplays() {
    if (!m_model.beginDisplayPreview()) {
      return;
    }
    m_seconds = 15;
    m_displayTimer.startRepeating(std::chrono::seconds(1), [this] {
      if (--m_seconds <= 0) {
        revertDisplays();
        feedback(i18n::tr("settings.displays.timeout"), Notice::Warning);
      } else if (m_countdown) {
        m_countdown->setText(i18n::trp("settings.displays.countdown", m_seconds));
        m_surface.requestLayout();
      }
    });
    requestBody(true);
    m_actionsDirty = true;
  }
  void SettingsWindow::keepDisplays() {
    m_displayTimer.stop();
    m_model.keepDisplays();
    if (syncUmbriel(UmbrielOperation::Save)) {
      feedback(i18n::tr("settings.displays.kept"), Notice::Success);
    }
    requestBody(true);
  }
  void SettingsWindow::revertDisplays() {
    m_displayTimer.stop();
    m_model.revertDisplays();
    feedback(i18n::tr("settings.displays.restored"), Notice::Success);
    requestBody(true);
  }

} // namespace pollen
