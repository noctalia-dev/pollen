#include "shell/bar/widgets/replay_widget.h"

#include "i18n/i18n.h"
#include "notification/notifications.h"
#include "pollen-desktop-ipc/recording.h"
#include "recording/recorder_indicator.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/style.h"

#include <format>
#include <optional>
#include <string>
#include <utility>

namespace {
  using State = RecorderService::State;
  using Mode = RecorderService::Mode;
  namespace rec = pollen::desktop::ipc::recording;

  void check(const RecorderService::Result& result) {
    if (!result) {
      notify::error("Pollen Desktop", i18n::tr("notifications.internal.replay-failed"), result.error());
    }
  }
} // namespace

void ReplayWidget::create() {
  const float size = (Style::baseGlyphSize + 2 * Style::spaceXs) * m_contentScale;
  auto makeButton = [&](Button** out, const char* icon, auto action) {
    return ui::button({
        .out = out,
        .glyph = m_showGlyph ? std::optional<std::string>(icon) : std::nullopt,
        .font = m_showGlyph ? std::nullopt : std::optional(labelFont().sized(labelFontSize(m_vertical))),
        .glyphSize = Style::baseGlyphSize * m_contentScale,
        .controlHeight = size,
        .variant = ButtonVariant::Ghost,
        .padding = 0,
        .styleRadius = Style::radiusLg,
        .styleRadiusScale = m_contentScale,
        .width = m_showGlyph ? std::optional(size) : std::nullopt,
        .height = size,
        .onClick = action,
    });
  };
  auto root = ui::node({});
  root->addChild(makeButton(&m_action, rec::replayIcon, [this] {
    const auto status = m_recorder.status();
    if (status.state == State::Idle) {
      check(m_recorder.start(Mode::Replay));
    } else if (status.state == State::Replaying && !status.savingReplay) {
      check(m_recorder.saveReplay());
    }
  }));
  root->addChild(makeButton(&m_stop, rec::replayStopIcon, [this] { check(m_recorder.stop(Mode::Replay)); }));
  if (!m_showGlyph) {
    m_stop->setText(i18n::tr("bar.widgets.recorder.stop-short"));
  }
  if (showsTooltip()) {
    m_stop->setTooltip(i18n::tr("bar.widgets.recorder.replay-stop"));
  }
  setRoot(std::move(root));
}

void ReplayWidget::doLayout(Renderer& renderer, float, float) {
  const auto status = m_recorder.status();
  const bool visible = !m_hideInactive || (status.state != State::Idle && status.mode == RecorderService::Mode::Replay);
  root()->setVisible(visible);
  root()->setParticipatesInLayout(visible);
  if (!visible) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  if (status.state == State::Idle && now >= m_nextAvailabilityCheck) {
    m_available = RecorderService::available();
    m_nextAvailabilityCheck = now + std::chrono::seconds(5);
  }
  const bool active = status.mode == Mode::Replay;
  const bool saving = status.savingReplay;
  const bool buffering = status.state == State::Replaying;
  if (m_showGlyph) {
    m_action->setGlyph(recording::replayGlyph(status));
  } else {
    m_action->setText(i18n::tr(buffering ? "bar.widgets.recorder.replay-save" : "control-center.tiles.replay"));
  }
  m_action->setSelected(buffering);
  m_action->setEnabled((status.state == State::Idle && m_available) || (buffering && !saving));
  if (showsTooltip()) {
    const auto* key = status.state == State::Idle
        ? (m_available ? "bar.widgets.recorder.replay-start" : "bar.widgets.recorder.unavailable")
        : !active                         ? "bar.widgets.recorder.replay-blocked"
        : status.state == State::Starting ? "bar.widgets.recorder.starting"
        : status.state == State::Stopping ? "bar.widgets.recorder.replay-stopping"
        : saving                          ? "bar.widgets.recorder.replay-saving"
                                          : "bar.widgets.recorder.replay-save";
    auto text = i18n::tr(key);
    if (buffering && !saving) {
      text += std::format(" · {}", formatClockTime(status.elapsed.count()));
    }
    m_action->setTooltip(text);
  }
  m_action->layout(renderer);
  m_stop->setVisible(active);
  if (active) {
    m_stop->setEnabled(status.state != State::Stopping);
    m_stop->layout(renderer);
  }
  layoutGlyphValue({
      .glyph = m_action,
      .value = m_stop,
      .vertical = m_vertical,
      .horizontalGap = Style::spaceXs * m_contentScale,
      .verticalGap = Style::spaceXs * m_contentScale,
  });
}
