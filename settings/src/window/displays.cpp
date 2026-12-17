#include "controls/ui_parts.h"
#include "i18n/i18n.h"
#include "window/settings_window.h"

#include <algorithm>
#include <chrono>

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
    auto swap = button(
        i18n::tr("settings.displays.swap"), "arrows-exchange",
        [this] {
          if (m_model.swapDisplays()) {
            requestBody(true);
          }
        },
        ButtonVariant::Outline, 32
    );
    swap->setEnabled(
        m_model.monitors().size() == 2 && !m_model.displayPreviewing() && m_umbrielFailure != UmbrielOperation::Load
    );
    header->addChild(std::move(swap));
    map->addChild(std::move(header));
    auto monitors = row(16);
    monitors->setJustify(FlexJustify::Center);
    monitors->setWrap(true);
    for (std::size_t slot = 0; slot < m_model.monitors().size(); ++slot) {
      const auto i = m_model.reversedDisplays() ? 1 - slot : slot;
      const bool active = i == m_model.selectedDisplay();
      auto monitor = column(8);
      const float width = i == 0 ? std::min(240.F, m_contentWidth * .45F) : std::min(190.F, m_contentWidth * .35F);
      monitor->setSize(width, 0);
      auto b = button(
          m_model.monitors()[i].name, "device-desktop",
          [this, i] {
            m_model.selectDisplay(i);
            requestBody(true);
          },
          active ? ButtonVariant::Primary : ButtonVariant::Outline, i == 0 ? 108 : 82
      );
      b->setGlyphSize(28);
      b->setSelected(active);
      monitor->addChild(std::move(b));
      monitors->addChild(std::move(monitor));
    }
    map->addChild(std::move(monitors));
    map->addChild(text(
        i18n::tr("settings.displays.editing", "name", m_model.monitors()[m_model.selectedDisplay()].name), 13,
        ColorRole::Primary, FontWeight::Medium
    ));
    map->addChild(
        text(i18n::tr("settings.displays.instructions"), 13, ColorRole::OnSurfaceVariant, FontWeight::Normal, 3)
    );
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
