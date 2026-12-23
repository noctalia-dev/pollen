#include "shell/bar/widgets/recorder_widget.h"

#include "cli/schema_capture.h"
#include "i18n/i18n.h"
#include "pollen-desktop-ipc/recording.h"
#include "recording/recorder_indicator.h"
#include "time/time_format.h"
#include "ui/builders.h"
#include "ui/palette.h"
#include "ui/style.h"

#include <algorithm>
#include <string>
#include <vector>

namespace {
  using State = RecorderService::State;
  using pollen::desktop::bar::Gesture;
  namespace msg = pollen::desktop::cli::msg;
  namespace rec = pollen::desktop::ipc::recording;
} // namespace

void RecorderWidget::create() {
  setRoot(
      ui::inputArea(
          {.tooltipProvider = [this] { return tooltip(); }}, ui::glyph({.out = &m_glyph, .glyph = rec::widgetIcon}),
          ui::label({
              .out = &m_elapsed,
              .text = formatClockTime(0),
              .font = labelFont().sized(labelFontSize(m_vertical)),
              .textAlign = TextAlign::Center,
              .visible = false,
          })
      )
  );
}

void RecorderWidget::doLayout(Renderer& renderer, float, float) {
  const auto status = m_recorder.status();
  const bool visible =
      !m_hideInactive || (status.state != State::Idle && status.mode == RecorderService::Mode::Recording);
  root()->setVisible(visible);
  root()->setParticipatesInLayout(visible);
  if (!visible) {
    return;
  }
  // Avoid searching PATH on every frame of a bar animation.
  const auto now = std::chrono::steady_clock::now();
  if (status.state == State::Idle && now >= m_nextAvailabilityCheck) {
    m_available = RecorderService::available();
    m_nextAvailabilityCheck = now + std::chrono::seconds(5);
  }
  const auto view = status.mode == RecorderService::Mode::Replay ? recording::indicator(State::Idle, false)
                                                                 : recording::indicator(status.state, m_available);
  const bool iconChanged = m_glyph->setGlyph(view.icon);
  m_glyph->setGlyphSize(Style::baseGlyphSize * m_contentScale);
  const auto color = colorSpecFromRole(view.role);
  m_glyph->setColor(status.state == State::Idle ? widgetIconColorOr(color) : color);
  m_glyph->measure(renderer);

  bool timeChanged = false;
  m_elapsed->setVisible(status.state == State::Recording || status.state == State::Paused);
  if (m_elapsed->visible()) {
    auto time = formatClockTime(status.elapsed.count());
    if (m_vertical) {
      std::ranges::replace(time, ':', '\n');
    }
    timeChanged = m_elapsed->setText(time);
    m_elapsed->setColor(widgetForegroundOr(colorSpecFromRole(ColorRole::OnSurface)));
  }
  // Keep the camera aligned with the timer's line even when only the icon is visible.
  m_elapsed->setFontSize(labelFontSize(m_vertical));
  m_elapsed->measure(renderer);
  layoutGlyphValue({
      .glyph = m_showGlyph ? m_glyph : nullptr,
      .value = m_elapsed,
      .vertical = m_vertical,
      .horizontalGap = Style::spaceXs * m_contentScale,
      .verticalGap = Style::spaceXs * m_contentScale,
      .minCross = m_vertical ? 0.0F : m_elapsed->height(),
  });
  if (iconChanged || timeChanged) {
    static_cast<InputArea*>(root())->requestTooltipRefresh();
  }
}

TooltipContent RecorderWidget::tooltip() const {
  const auto status = m_recorder.status();
  if (status.mode == RecorderService::Mode::Replay) {
    return i18n::tr("bar.widgets.recorder.recording-blocked");
  }
  auto title = i18n::tr(recording::indicator(status.state, m_available).title);
  if (status.state == State::Stopping || (status.state == State::Idle && !m_available)) {
    return title;
  }
  const bool timed = status.state == State::Recording || status.state == State::Paused;
  std::vector<TooltipRow> rows{{title, timed ? formatClockTime(status.elapsed.count()) : ""}};
  const auto* left = gestureBindings().find(Gesture::Left);
  if (left && left->verb == msg::recordingToggle.name) {
    const auto* action = status.state == State::Idle ? "bar.widgets.recorder.start"
        : status.state == State::Starting            ? "bar.widgets.recorder.cancel"
                                                     : "bar.widgets.recorder.stop";
    rows.push_back({i18n::tr("bar.widgets.recorder.left"), i18n::tr(action)});
  }
  const auto* right = gestureBindings().find(Gesture::Right);
  if (timed && right && right->verb == msg::recordingPauseToggle.name) {
    rows.push_back(
        {i18n::tr("bar.widgets.recorder.right"),
         i18n::tr(status.state == State::Paused ? "bar.widgets.recorder.resume" : "bar.widgets.recorder.pause")}
    );
  }
  return rows;
}
