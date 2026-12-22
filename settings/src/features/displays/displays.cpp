#include "core/log.h"
#include "features/displays/display_controller.h"
#include "i18n/i18n.h"
#include "ui/controls/box.h"
#include "ui/ui_parts.h"

#include <algorithm>
#include <format>

namespace pollen {
  using namespace parts;
  using parts::text;

  namespace {
    std::string displayCountdownText(int seconds) { return i18n::trp("settings.displays.countdown", seconds); }
  } // namespace

  DisplayController::DisplayController(DisplayHost host) : m_host(std::move(host)) {}

  void DisplayController::addActions(Flex& content, float width) {
    auto panel = row(Style::spaceSm);
    panel->setSize(width, 60);
    panel->setPadding(Style::spaceSm, Style::spaceMd);
    panel->setStyleRadius(Style::radiusLg);
    panel->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
    panel->addChild(icon("device-desktop", Style::fontSizeHeader * 1.1F));
    panel->addChild(
        text(i18n::tr("settings.displays.ready"), Style::fontSizeTitle, ColorRole::OnSurface, FontWeight::SemiBold)
    );
    panel->addChild(ui::spacer());
    panel->addChild(button(
        i18n::tr("settings.displays.discard"), "x",
        [this] {
          m_host.model.discardDisplayDraft();
          m_host.feedback(i18n::tr("settings.displays.discarded"), Notice::Success);
          m_host.rebuildBody();
        },
        ButtonVariant::Ghost, Style::controlHeightSm
    ));
    panel->addChild(button(
        i18n::tr("settings.displays.preview"), "device-desktop", [this] { preview(); }, ButtonVariant::Primary,
        Style::controlHeightSm
    ));
    content.addChild(std::move(panel));
  }

  void DisplayController::addConfirmation(Box& dialog) {
    auto message =
        text(displayCountdownText(m_seconds), Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 2);
    message->setMaxWidth(dialog.width() - 40);
    m_countdown = place(dialog, std::move(message), 20, 64);
    auto actions = row(Style::spaceSm);
    actions->setSize(dialog.width() - 40, 38);
    actions->addChild(ui::spacer());
    auto revertButton = button(
        i18n::tr("settings.displays.revert"), "arrow-back-up", [this] { revert(); }, ButtonVariant::Outline,
        Style::controlHeight
    );
    revertButton->inputArea()->setTabFocusKey("display-revert");
    actions->addChild(std::move(revertButton));
    actions->addChild(button(
        i18n::tr("settings.displays.keep"), "check", [this] { keep(); }, ButtonVariant::Primary, Style::controlHeight
    ));
    place(dialog, std::move(actions), 20, dialog.height() - 58);
  }

  void DisplayController::addMap(Flex& content, float width) {
    auto section = column(Style::spaceSm);
    auto map = card(Style::spaceLg, Style::spaceMd);
    auto header = row(Style::spaceSm);
    header->addChild(sectionTitle(i18n::tr("settings.displays.arrangement")));
    header->addChild(ui::spacer());
    const auto selected = m_host.model.selectedDisplay();
    const auto layout = m_host.model.displayLayout();
    const bool editable = m_host.umbriel.writable() && !m_host.model.displayPreviewing();
    auto names = m_host.model.outputNames();
    for (std::size_t i = 0; i < names.size(); ++i) {
      names[i] = std::format("{}  ·  {}", i + 1, names[i]);
    }
    header->addChild(
        ui::select({
            .options = std::move(names),
            .selectedIndex = selected,
            .controlHeight = Style::controlHeightSm,
            .width = 180,
            .height = Style::controlHeightSm,
            .onSelectionChanged = [this](std::size_t index, std::string_view) {
              m_host.model.selectDisplay(index);
              m_host.rebuildBody();
            },
        })
    );
    section->addChild(std::move(header));
    auto details = row(Style::spaceSm);
    if (editable && layout.size() > 1) {
      const bool connected = displaysConnected(layout);
      auto hint = text(
          i18n::tr(connected ? "settings.displays.instructions" : "settings.displays.gap"), Style::fontSizeCaption,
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
      auto position = text("", Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
      auto showPosition = [label = position.get(), initial](std::optional<DisplayPosition> target) {
        const auto point = target ? target : initial;
        label->setText(point ? i18n::tr("settings.displays.position", "x", point->x, "y", point->y) : "");
      };
      showPosition(initial);
      details->addChild(std::move(position));
      map->addChild(displayMap(
          m_host.model, width - 32, editable, [this] { m_host.rebuildBody(); },
          {.precise = [this] { return m_host.shiftHeld(); }, .onPosition = std::move(showPosition)}
      ));
    }
    map->addChild(std::move(details));
    section->addChild(std::move(map));
    content.addChild(std::move(section));
  }

  DisplayController::~DisplayController() {
    m_timer.stop();
    if (auto result = m_host.umbriel.displays.cancel(); !result) {
      logError("Cannot restore display layout on exit: {}", result.error());
    }
  }

  void DisplayController::preview() {
    using Error = umbriel::DisplayPreview::Error;
    if (!m_host.canPreview()) {
      return;
    }
    m_host.invalidateRefresh();
    const auto timeout = m_host.umbriel.displays.begin(m_host.model);
    if (!timeout) {
      switch (timeout.error()) {
      case Error::RuntimeConflict:
        m_host.feedback(i18n::tr("settings.displays.runtime-conflict"), Notice::Warning);
        break;
      case Error::Outdated:
        m_host.feedback(i18n::tr("settings.displays.outdated"), Notice::Warning);
        break;
      case Error::Unsupported:
        m_host.feedback(i18n::tr("settings.displays.preview-unsupported"), Notice::Warning);
        break;
      case Error::Busy:
        m_host.feedback(i18n::tr("settings.displays.preview-busy"), Notice::Warning);
        break;
      case Error::Failed:
        m_host.feedback(i18n::tr("settings.displays.preview-failed"), Notice::Error);
        break;
      }
      return;
    }
    m_host.openPreviewModal();
    m_seconds = static_cast<int>(std::chrono::ceil<std::chrono::seconds>(*timeout).count());
    m_deadline = std::chrono::steady_clock::now() + *timeout;
    m_timer.startRepeating(std::chrono::seconds(1), [this] {
      m_seconds = static_cast<int>(
          std::chrono::ceil<std::chrono::seconds>(m_deadline - std::chrono::steady_clock::now()).count()
      );
      if (m_seconds <= 0) {
        revert(true);
      } else if (m_countdown) {
        m_countdown->setText(displayCountdownText(m_seconds));
        m_host.requestLayout();
      }
    });
    m_host.rebuildBody();
  }

  void DisplayController::keep() {
    if (std::chrono::steady_clock::now() >= m_deadline) {
      revert(true);
      return;
    }
    m_timer.stop();
    auto result = m_host.umbriel.displays.keep(m_host.model);
    if (!result) {
      logError("Umbriel display save: {}", result.error());
      m_host.model.revertDisplays();
    }
    finishPreview(
        result ? "settings.displays.kept" : "settings.window.save-failed", result ? Notice::Success : Notice::Error
    );
  }

  void DisplayController::finishPreview(std::string_view messageKey, Notice kind) {
    m_timer.stop();
    m_host.closeModal();
    if (auto result = m_host.umbriel.displays.cancel(); !result) {
      logError("Umbriel display rollback: {}", result.error());
      m_host.feedback(i18n::tr("settings.displays.rollback-failed"), Notice::Error);
    } else {
      m_host.feedback(i18n::tr(messageKey), kind);
    }
    m_host.rebuildBody();
  }

  void DisplayController::revert(bool timeout) {
    m_host.model.revertDisplays();
    finishPreview(
        timeout ? "settings.displays.timeout" : "settings.displays.restored",
        timeout ? Notice::Warning : Notice::Success
    );
  }

} // namespace pollen
