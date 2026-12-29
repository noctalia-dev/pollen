#include "core/log.h"
#include "features/displays/display_controller.h"
#include "features/login/display_sync.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/login.h"
#include "ui/action_overlay.h"
#include "ui/controls/scroll_view.h"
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

  void DisplayController::addConfirmation(ScrollView& body, Flex& actions, const umbriel::DisplayFeedback& issues) {
    auto message =
        text(displayCountdownText(m_seconds), Style::fontSizeBody, ColorRole::OnSurfaceVariant, FontWeight::Normal, 2);
    m_countdown = message.get();
    body.content()->addChild(std::move(message));
    for (const auto& issue : issues) {
      const auto title = std::format("{} · {}", issue.output, setting(issue.field).title());
      auto detail = copyBlock(title, i18n::tr(issue.messageKey), Style::fontSizeBody);
      detail->setFlexGrow(0);
      body.content()->addChild(std::move(detail));
    }
    actions.addChild(ui::spacer());
    auto revertButton = button(
        i18n::tr("settings.displays.revert"), "arrow-back-up", [this] { revert(); }, ButtonVariant::Outline,
        Style::controlHeight
    );
    revertButton->inputArea()->setTabFocusKey("display-revert");
    actions.addChild(std::move(revertButton));
    actions.addChild(button(
        i18n::tr("settings.displays.keep"), "check", [this] { keep(); }, ButtonVariant::Primary, Style::controlHeight
    ));
  }

  Flex& DisplayController::addDisplays(Flex& content, float width, std::unique_ptr<Button> reset) {
    auto& model = m_host.model;
    const bool editable = m_host.umbriel.writable() && !model.displayPreviewing();
    auto heading = row();
    heading->setMinHeight(Style::controlHeightSm);
    heading->addChild(sectionTitle(i18n::tr("settings.displays.connected")));
    if (reset) {
      heading->addChild(std::move(reset));
    }
    heading->addChild(ui::spacer());
    if (model.monitors().size() > 1) {
      auto identify = button(
          i18n::tr("settings.displays.identify"), "device-desktop-search",
          [this] {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
            auto result =
                desktop::ipc::identifyDisplays(desktop::ipc::socketPath(), m_host.model.outputNames(), deadline);
            if (!result || !result->get<bool>()) {
              m_host.feedback(i18n::tr("settings.displays.identify-failed"), Notice::Error);
            }
          },
          ButtonVariant::Outline, Style::controlHeightSm
      );
      identify->inputArea()->setTabFocusKey("display-identify");
      heading->addChild(std::move(identify));
    }
    content.addChild(std::move(heading));
    auto& rows = optionGroup(content, {});
    for (std::size_t i = 0; i < model.monitors().size(); ++i) {
      const auto& name = model.monitors()[i].name;
      const bool enabled = model.displayEnabled(i);
      const bool selectable = enabled && model.canDisableDisplay(i);
      auto line = row(Style::spaceMd);
      padRow(*line);
      line->setStyleRadius(Style::radiusMd);
      auto glyph = icon("device-desktop", Style::fontSizeHeader, ColorRole::OnSurfaceVariant);
      auto title =
          text(std::format("{}  ·  {}", i + 1, name), Style::fontSizeBody, ColorRole::OnSurface, FontWeight::SemiBold);
      title->setEllipsize(TextEllipsize::End);
      title->setFlexGrow(1);
      auto summary = i18n::tr("settings.options.off");
      if (enabled) {
        const auto& mode = std::get<std::string>(model.outputValueAt(setting("output.mode"), i));
        const auto scale = std::format("{}%", std::get<int>(model.outputValueAt(setting("output.scale"), i)));
        summary = mode.contains(" × ") ? std::format("{}  ·  {}", mode, scale) : scale;
      }
      auto detail = text(summary, Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
      ActionOverlayOptions options{
          .chosen = i == model.selectedDisplay(),
          .style = {},
          .parts = {
              {glyph.get(), ColorRole::OnSurfaceVariant}, {title.get()}, {detail.get(), ColorRole::OnSurfaceVariant}
          }
      };
      line->addChild(std::move(glyph));
      line->addChild(std::move(title));
      line->addChild(std::move(detail));
      line->addChild(
          ui::toggle({
              .checkedImmediate = enabled,
              .enabled = editable && (!enabled || selectable),
              .onChange =
                  [this, i](bool on) {
                    if (!m_host.model.setDisplayEnabled(i, on)) {
                      m_host.feedback(i18n::tr("settings.displays.keep-one"), Notice::Warning);
                    }
                    m_host.rebuildBody();
                  },
              .configure = [&name](Toggle& toggle) { toggle.setTabFocusKey("display-enabled-" + name); },
          })
      );
      if (selectable) {
        auto item = ui::actionItem(
            std::move(line),
            [this, i] {
              m_host.model.selectDisplay(i);
              m_host.rebuildBody();
            },
            std::move(options)
        );
        item->setTabFocusKey("display-select-" + name);
        rows.addChild(std::move(item));
      } else {
        rows.addChild(std::move(line));
      }
    }

    const auto layout = model.displayLayout();
    if (layout.size() > 1) {
      addMap(content, width, layout, editable);
    }
    return rows;
  }

  void DisplayController::addMap(Flex& content, float width, const std::vector<DisplayRect>& layout, bool editable) {
    auto section = column(Style::spaceSm);
    section->addChild(sectionTitle(i18n::tr("settings.displays.arrangement")));
    auto map = card(Style::spaceLg, Style::spaceMd);
    auto details = row(Style::spaceSm);
    if (editable) {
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
    const auto current = std::ranges::find(layout, m_host.model.selectedDisplay(), &DisplayRect::index);
    const auto initial = current != layout.end() ? std::optional(current->position) : std::nullopt;
    auto position = text("", Style::fontSizeCaption, ColorRole::OnSurfaceVariant);
    auto showPosition = [label = position.get(), initial](std::optional<DisplayPosition> target) {
      const auto point = target ? target : initial;
      label->setText(point ? i18n::tr("settings.displays.position", "x", point->x, "y", point->y) : "");
    };
    showPosition(initial);
    details->addChild(std::move(position));
    map->addChild(displayMap(
        m_host.model, width - 2 * Style::spaceLg, editable, [this] { m_host.rebuildBody(); },
        {.precise = [this] { return m_host.shiftHeld(); }, .onPosition = std::move(showPosition)}
    ));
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
      case Error::NoDisplay:
        m_host.feedback(i18n::tr("settings.displays.keep-one"), Notice::Warning);
        break;
      case Error::Rejected:
        m_host.feedback(i18n::tr("settings.displays.preview-rejected"), Notice::Error);
        break;
      case Error::TimedOut:
        m_host.feedback(i18n::tr("settings.displays.preview-no-reply"), Notice::Error);
        break;
      case Error::RollbackFailed:
        m_host.feedback(i18n::tr("settings.displays.rollback-failed"), Notice::Error);
        break;
      case Error::Failed:
        m_host.feedback(i18n::tr("settings.displays.preview-failed"), Notice::Error);
        break;
      }
      return;
    }
    m_deadline = std::chrono::steady_clock::now() + *timeout;
    m_seconds = static_cast<int>(std::chrono::ceil<std::chrono::seconds>(*timeout).count());
    m_host.dialogs.open(
        [this, issues = m_host.umbriel.displays.feedback(m_host.model)] {
          const auto forgetCountdown = [this] { m_countdown = nullptr; };
          return Dialog{
              .glyph = "device-desktop",
              .title = i18n::tr("settings.displays.keep-question"),
              .width = 480,
              .height = 420,
              .content =
                  DraftContent{
                      .fill = [this,
                               issues](ScrollView& body, Flex& actions) { addConfirmation(body, actions, issues); }
                  },
              .cancel = [this] { revert(); },
              .beforeRebuild = forgetCountdown,
              .onClose = forgetCountdown,
          };
        },
        "display-revert"
    );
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
    umbriel::Json confirmed;
    auto result = m_host.umbriel.displays.keep(m_host.model, &confirmed);
    if (!result) {
      logError("Umbriel display save: {}", result.error());
      m_host.model.revertDisplays();
    } else {
      m_loginSync.start(
          [outputs = std::move(confirmed)](GCancellable* cancel) {
            return login::request(login::status, nullptr, cancel) != login::State::Mine
                || login::syncDisplays(outputs, cancel);
          },
          [this](bool ok) {
            if (!ok) {
              m_host.feedback(i18n::tr("settings.login.displays"), Notice::Warning);
            }
          }
      );
    }
    finishPreview(
        result ? "settings.displays.kept" : "settings.window.save-failed", result ? Notice::Success : Notice::Error
    );
  }

  void DisplayController::finishPreview(std::string_view messageKey, Notice kind) {
    m_timer.stop();
    m_host.dialogs.close();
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
