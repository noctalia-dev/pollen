#include "shell/control_center/tabs/audio/program_row.h"

#include "i18n/i18n.h"
#include "icons/icon_resolver.h"
#include "pipewire/pipewire_service.h"
#include "render/core/renderer.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/audio/program_identity.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/image.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string_view>
#include <utility>

using namespace control_center;

namespace {

  constexpr float kIdentityGrow = 0.85F;

  // Application icons for the rows. Must stay function-local: at TU scope
  // its icon-theme walk runs before main(), on every CLI invocation.
  IconResolver& programIconResolver() {
    static IconResolver resolver;
    return resolver;
  }

} // namespace

ProgramVolumeRow::ProgramVolumeRow(
    PipeWireService& audio, std::uint32_t id, float sliderMax, float scale, Callbacks callbacks
)
    : m_audio(audio), m_id(id), m_callbacks(std::move(callbacks)) {
  setDirection(FlexDirection::Horizontal);
  setAlign(FlexAlign::Center);
  setGap(Style::spaceMd * scale);
  setMinHeight(Style::controlHeightLg * scale);
  m_iconSize = Style::baseGlyphSize * 1.5F * scale;

  addChild(iconButton(
      scale, "volume",
      [this] {
        m_audio.setProgramOutputMuted(m_id, !m_muted);
        PanelManager::instance().refresh();
      },
      &m_muteButton
  ));

  auto identity = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm * scale, .flexGrow = kIdentityGrow});
  identity->addChild(
      ui::image({
          .out = &m_icon,
          .fit = ImageFit::Contain,
          .styleRadius = Style::radiusMd,
          .styleRadiusScale = scale,
          .width = m_iconSize,
          .height = m_iconSize,
          .visible = false,
          .configure = [this](Image& image) {
            image.setAsyncReadyCallback([this] {
              if (m_icon->loadState() == ImageLoadState::Failed) {
                m_icon->setVisible(false);
                m_lastIconPath.clear();
              }
              PanelManager::instance().requestLayout();
            });
          },
      })
  );
  identity->addChild(levelLabels(scale, {.out = &m_appNameLabel}, {.out = &m_subtitleLabel, .visible = false}));
  auto route =
      iconButton(scale, "headphones", [this] { m_callbacks.openRoutingMenu(*m_routingButton); }, &m_routingButton);
  route->setTooltip(i18n::tr("control-center.audio.route"));
  identity->addChild(std::move(route));
  addChild(std::move(identity));

  addChild(levelSlider(
      scale, &m_slider, sliderMax,
      [this](double value) {
        if (m_syncing) {
          return;
        }
        m_valueLabel->setText(std::format("{:.0f}%", value * 100));
        m_callbacks.queueVolume(static_cast<float>(value));
      },
      [this] { m_callbacks.commitVolume(); }
  ));
  addChild(levelPercent(scale, &m_valueLabel));
}

void ProgramVolumeRow::doLayout(Renderer& renderer) {
  const bool changed = m_iconState.update(AppIconSource::DESKTOP);
  if (changed || m_iconDirty) {
    m_iconDirty = false;
    const int targetPx = static_cast<int>(std::round(m_iconSize));
    const auto icon = programIconResolver().resolveAppIcon(
        {
            .appId = m_appId,
            .desktopIcon = m_desktopIcon,
            .fallbackNames = m_iconCandidates,
            .fallbackIcon = {},
        },
        targetPx
    );
    if (!icon.empty() && (changed || icon.icon.path != m_lastIconPath)) {
      m_icon->setSourceAppIcon(renderer, icon, targetPx);
    }
    m_lastIconPath = icon.icon.path;
    m_icon->setVisible(!icon.empty() && m_icon->loadState() != ImageLoadState::Failed);
  }

  Flex::doLayout(renderer);
}

LayoutSize ProgramVolumeRow::doMeasure(Renderer& renderer, const LayoutConstraints& constraints) {
  return measureByLayout(renderer, constraints);
}

void ProgramVolumeRow::doArrange(Renderer& renderer, const LayoutRect& rect) { arrangeByLayout(renderer, rect); }

void ProgramVolumeRow::setIconColorization(std::optional<ColorSpec> tint) { m_icon->setAppIconColorization(tint); }

bool ProgramVolumeRow::dragging() const noexcept { return m_slider->dragging(); }

void ProgramVolumeRow::syncFromNode(
    const AudioNode& node, const MprisPlayerInfo* player, float sliderMax, std::size_t mprisPlayerCount
) {
  const bool isSink = node.mediaClass == "Audio/Sink";
  const program_identity::ProgramIdentity resolved = isSink
      ? program_identity::ProgramIdentity{.displayName = audioDeviceLabel(node)}
      : program_identity::resolve(node, player);
  const std::string& resolvedAppName = resolved.displayName;
  program_identity::logDesktopEntryMatchIfChanged(m_desktopMatchLogKey, node.id, resolved.desktop);
  program_identity::logResolutionIfChanged(m_programResolutionLogKey, node, player, resolvedAppName, mprisPlayerCount);

  const std::string title = program_identity::mediaTitle(node, player, resolvedAppName);
  m_appNameLabel->setText(resolvedAppName);
  const bool showSubtitle = !isSink && !title.empty() && title != resolvedAppName;
  if (m_subtitleLabel->visible() != showSubtitle) {
    m_subtitleLabel->setVisible(showSubtitle);
  }
  if (showSubtitle) {
    if (m_subtitleLabel->text() != title) {
      m_subtitleLabel->setText(title);
    }
  } else if (!m_subtitleLabel->text().empty()) {
    m_subtitleLabel->setText("");
  }

  const float displayedVolume = std::max(0.0F, node.volume);
  m_muted = node.muted;
  m_muteButton->setGlyph(m_muted ? "volume-off" : "volume");
  m_slider->setOpacity(m_muted ? 0.45F : 1.0F);
  m_routingButton->setVisible(!isSink);
  m_routingButton->setSelected(node.routePinned);
  if (!m_slider->dragging()) {
    m_syncing = true;
    m_slider->setRange(0.0F, sliderMax);
    m_slider->setValue(std::min(displayedVolume, sliderMax));
    m_syncing = false;
    m_valueLabel->setText(std::format("{:.0f}%", displayedVolume * 100));
  }

  auto names = program_identity::iconNames(node, resolvedAppName);
  // Output devices are not applications, so they get no generic application icon.
  if (!isSink) {
    names.emplace_back(AppIconRequest{}.fallbackIcon);
  }
  const auto& id = resolved.desktop ? resolved.desktop->id : node.applicationId;
  const std::string_view desktopIcon = resolved.desktop ? std::string_view(resolved.desktop->icon) : std::string_view{};
  if (m_appId != id || m_desktopIcon != desktopIcon || m_iconCandidates != names) {
    m_appId = id;
    m_desktopIcon = desktopIcon;
    m_iconCandidates = std::move(names);
    m_iconDirty = true;
  }
}
