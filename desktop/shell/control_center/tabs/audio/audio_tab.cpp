#include "shell/control_center/tabs/audio/audio_tab.h"

#include "i18n/i18n.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/panel/panel_manager.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"

#include <utility>

AudioTab::AudioTab(
    PipeWireService* audio, EasyEffectsService* easyEffects, MprisService* mpris, ConfigService* config,
    WaylandConnection* wayland, RenderContext* renderContext
)
    : m_easyEffects(easyEffects), m_deviceMenu(*wayland, *renderContext),
      m_output(AudioEffectsProfileKind::Output, audio, easyEffects, *config, m_deviceMenu),
      m_input(AudioEffectsProfileKind::Input, audio, easyEffects, *config, m_deviceMenu),
      m_programs(audio, mpris, *config, m_deviceMenu) {
  m_appIconColorizeConn =
      shellAppIconColorizationChanged().connect([] { PanelManager::instance().requestUpdateOnly(); });
}

AudioTab::~AudioTab() = default;

bool AudioTab::dragging() const noexcept { return m_output.dragging() || m_input.dragging() || m_programs.dragging(); }

bool AudioTab::dismissTransientUi() { return m_deviceMenu.dismiss(); }

std::unique_ptr<Flex> AudioTab::create() {
  const float scale = contentScale();

  auto devices = ui::row(
      {.align = FlexAlign::Stretch, .gap = Style::spaceLg * scale}, m_output.create(scale, panelCardOpacity()),
      ui::separator({}), m_input.create(scale, panelCardOpacity())
  );
  auto tab = ui::column(
      {.out = &m_rootLayout, .align = FlexAlign::Stretch, .gap = Style::spaceMd * scale}, std::move(devices),
      ui::separator({})
  );
  tab->addChild(
      ui::label(
          {.text = i18n::tr("control-center.audio.application-volumes"),
           .font = {.size = Style::fontSizeTitle * scale, .weight = FontWeight::SemiBold}}
      )
  );

  tab->addChild(m_programs.create(scale));

  if (m_easyEffects != nullptr) {
    m_easyEffects->refreshProfiles();
    m_easyEffects->refreshActiveEffectsProfiles();
  }

  return tab;
}

void AudioTab::doLayout(Renderer& renderer, float contentWidth, float bodyHeight) {
  if (m_rootLayout == nullptr) {
    return;
  }

  m_rootLayout->setSize(contentWidth, bodyHeight);
  m_rootLayout->layout(renderer);
}

void AudioTab::doUpdate(Renderer& renderer) {
  if (!m_rootLayout) {
    return;
  }
  m_programs.sync(renderer);
  m_output.sync();
  m_input.sync();
}

void AudioTab::onClose() {
  m_output.onClose();
  m_input.onClose();
  m_programs.onClose();
  m_deviceMenu.close();
  m_rootLayout = nullptr;
}
