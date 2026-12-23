#include "shell/control_center/tabs/audio/audio_tab.h"

#include "config/config_service.h"
#include "core/ui_phase.h"
#include "dbus/mpris/mpris_service.h"
#include "i18n/i18n.h"
#include "icons/app_icon_state.h"
#include "icons/icon_resolver.h"
#include "pipewire/pipewire_service.h"
#include "render/core/renderer.h"
#include "render/scene/node.h"
#include "shell/app_icon_colorization_settings.h"
#include "shell/control_center/tab.h"
#include "shell/control_center/tabs/audio/program_identity.h"
#include "shell/panel/panel_manager.h"
#include "shell/tooltip/tooltip_manager.h"
#include "system/easyeffects_service.h"
#include "ui/builders.h"
#include "ui/controls/context_menu.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/controls/image.h"
#include "ui/palette.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <memory>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace control_center;

namespace {

  constexpr auto kVolumeCommitInterval = std::chrono::milliseconds(16);

  // Application icons for AudioTab rows. Must stay function-local: at TU scope
  // its icon-theme walk runs before main(), on every CLI invocation.
  IconResolver& audioTabIconResolver() {
    static IconResolver resolver;
    return resolver;
  }

  std::vector<MprisPlayerInfo> allMprisPlayers(const MprisService* mpris) {
    if (mpris == nullptr) {
      return {};
    }
    return mpris->listPlayers();
  }

  // Hide devices whose active route is unavailable (e.g. an HDMI port with nothing plugged in), but
  // always keep the current default so the active selection is never hidden.
  std::vector<AudioNode> availableDevices(std::span<const AudioNode> devices, std::uint32_t defaultId) {
    std::vector<AudioNode> out;
    out.reserve(devices.size());
    for (const auto& device : devices) {
      if (device.available || device.id == defaultId) {
        out.push_back(device);
      }
    }
    return out;
  }

  std::vector<std::string_view> deviceLabelTokens(std::string_view label) {
    std::vector<std::string_view> tokens;
    std::size_t pos = 0;
    while (pos < label.size()) {
      while (pos < label.size() && label[pos] == ' ') {
        ++pos;
      }
      const std::size_t start = pos;
      while (pos < label.size() && label[pos] != ' ') {
        ++pos;
      }
      if (pos > start) {
        tokens.push_back(label.substr(start, pos - start));
      }
    }
    return tokens;
  }

  std::size_t commonTokenCount(std::span<const std::string_view> a, std::span<const std::string_view> b) {
    const std::size_t limit = std::min(a.size(), b.size());
    std::size_t count = 0;
    while (count < limit && a[count] == b[count]) {
      ++count;
    }
    return count;
  }

  std::string joinTokens(std::span<const std::string_view> tokens) {
    std::string out;
    for (const std::string_view token : tokens) {
      if (!out.empty()) {
        out.push_back(' ');
      }
      out.append(token);
    }
    return out;
  }

  struct DeviceMenuItem {
    std::uint32_t id = 0;
    std::string label;
    bool selected = false;
  };

  // PipeWire sink/source descriptions are "card + profile/port" concatenations, so a multi-port card
  // yields several near-identical labels. Fold labels sharing a substantial token prefix under one
  // non-interactive header so each entry carries only its distinguishing tail.
  std::vector<ContextMenuControlEntry> buildDeviceMenuEntries(std::vector<DeviceMenuItem> items) {
    constexpr std::size_t kMinSharedTokens = 2;

    std::ranges::sort(items, [](const DeviceMenuItem& a, const DeviceMenuItem& b) {
      return std::tie(a.label, a.id) < std::tie(b.label, b.id);
    });

    std::vector<std::vector<std::string_view>> tokens;
    tokens.reserve(items.size());
    for (const DeviceMenuItem& item : items) {
      tokens.push_back(deviceLabelTokens(item.label));
    }

    auto deviceEntry = [](const DeviceMenuItem& item, std::string label, std::uint8_t indentLevel = 0) {
      return ContextMenuControlEntry{
          .id = static_cast<std::int32_t>(item.id),
          .label = std::move(label),
          .checkmark = true,
          .toggleState = item.selected ? 1 : 0,
          .indentLevel = indentLevel,
          .ellipsize = TextEllipsize::Middle,
      };
    };

    std::vector<ContextMenuControlEntry> entries;
    entries.reserve(items.size());
    std::size_t i = 0;
    while (i < items.size()) {
      // Grow the run while the shared token prefix stays substantial.
      std::size_t shared = tokens[i].size();
      std::size_t j = i + 1;
      while (j < items.size()) {
        const std::size_t common = commonTokenCount(std::span(tokens[i]).first(shared), tokens[j]);
        if (common < kMinSharedTokens) {
          break;
        }
        shared = common;
        ++j;
      }
      // A member whose whole label is the shared prefix would fold to an empty entry; keep such
      // runs unfolded (the first item is emitted alone and grouping restarts at the next one).
      bool foldable = j - i >= 2;
      for (std::size_t k = i; foldable && k < j; ++k) {
        foldable = tokens[k].size() > shared;
      }
      if (foldable) {
        entries.push_back({
            .label = joinTokens(std::span(tokens[i]).first(shared)),
            .header = true,
            .ellipsize = TextEllipsize::Middle,
        });
        for (std::size_t k = i; k < j; ++k) {
          entries.push_back(deviceEntry(items[k], joinTokens(std::span(tokens[k]).subspan(shared)), 1));
        }
        if (j < items.size()) {
          entries.push_back({.separator = true});
        }
        i = j;
      } else {
        entries.push_back(deviceEntry(items[i], items[i].label));
        ++i;
      }
    }
    return entries;
  }

  void showAudioMenu(
      ContextMenuPopup& popup, Node& anchor, float scale, std::vector<ContextMenuControlEntry> entries,
      std::function<void(std::uint32_t)> activate
  ) {
    auto& panels = PanelManager::instance();
    const auto parent = panels.fallbackPopupParentContext();
    if (!parent || entries.empty()) {
      return;
    }

    float x = 0.0F;
    float y = 0.0F;
    Node::absolutePosition(&anchor, x, y);
    TooltipManager::instance().forceDestroy();
    popup.setOnActivate([activate = std::move(activate)](const ContextMenuControlEntry& entry) {
      activate(static_cast<std::uint32_t>(std::max<std::int32_t>(0, entry.id)));
    });
    popup.setOnDismissed([surface = parent->surface] {
      // The panel manager may already be gone when the popup is destroyed at shutdown.
      if (auto* manager = PanelManager::current()) {
        manager->clearActivePopup();
        manager->endAttachedPopup(surface);
      }
    });
    popup.open({
        .entries = std::move(entries),
        .variant = ContextMenuVariant::Picker,
        .minMenuWidth = std::max(anchor.width(), Style::fontSizeBody * 17 * scale),
        .contentScale = scale,
        .maxVisible = 10,
        .anchor =
            {.x = static_cast<std::int32_t>(x),
             .y = static_cast<std::int32_t>(y),
             .width = static_cast<std::int32_t>(anchor.width()),
             .height = static_cast<std::int32_t>(anchor.height())},
        .parent = {.attach = parent->attach, .output = parent->output},
        .pointerParentSurface = parent->surface,
    });
    if (popup.isOpen()) {
      panels.beginAttachedPopup(parent->surface);
      panels.setActivePopup(&popup);
    }
  }

  constexpr float kIdentityGrow = 0.85F;

  class ProgramVolumeRow : public Flex {
  public:
    void setIconColorization(std::optional<ColorSpec> tint) { m_icon->setAppIconColorization(tint); }

    ProgramVolumeRow(
        PipeWireService* audio, std::uint32_t id, float sliderMax, float scale,
        std::function<void(float)> onQueueVolume, std::function<void()> onCommitVolume
    )
        : m_audio(audio), m_id(id), m_onQueueVolume(std::move(onQueueVolume)),
          m_onCommitVolume(std::move(onCommitVolume)) {
      setDirection(FlexDirection::Horizontal);
      setAlign(FlexAlign::Center);
      setGap(Style::spaceMd * scale);
      setMinHeight(Style::controlHeightLg * scale);
      m_iconSize = Style::baseGlyphSize * 1.5F * scale;

      addChild(iconButton(
          scale, "volume",
          [this] {
            if (m_audio) {
              m_audio->setProgramOutputMuted(m_id, !m_muted);
              PanelManager::instance().refresh();
            }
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
      auto route = iconButton(
          scale, "headphones",
          [this] {
            if (m_onRoutingMenuRequested) {
              m_onRoutingMenuRequested(m_routingButton);
            }
          },
          &m_routingButton
      );
      route->setTooltip(i18n::tr("control-center.audio.route"));
      identity->addChild(std::move(route));
      addChild(std::move(identity));

      addChild(levelSlider(
          scale, &m_slider, sliderMax,
          [this](double value) {
            if (m_syncing || !m_audio) {
              return;
            }
            m_valueLabel->setText(std::format("{:.0f}%", value * 100));
            m_onQueueVolume(static_cast<float>(value));
          },
          [this] { m_onCommitVolume(); }
      ));
      addChild(levelPercent(scale, &m_valueLabel));
    }

    void doLayout(Renderer& renderer) override {
      if (m_icon != nullptr) {
        const bool changed = m_iconState.update(AppIconSource::DESKTOP);
        if (changed || m_iconDirty) {
          m_iconDirty = false;
          const int targetPx = static_cast<int>(std::round(m_iconSize));
          const auto icon = audioTabIconResolver().resolveAppIcon(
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
      }

      Flex::doLayout(renderer);
    }

    LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
      return measureByLayout(renderer, constraints);
    }

    void doArrange(Renderer& renderer, const LayoutRect& rect) override { arrangeByLayout(renderer, rect); }

    void setRoutingMenuRequestedCallback(std::function<void(Node*)> callback) {
      m_onRoutingMenuRequested = std::move(callback);
    }

    void
    syncFromNode(const AudioNode& node, const MprisPlayerInfo* player, float sliderMax, std::size_t mprisPlayerCount) {
      const bool isSink = node.mediaClass == "Audio/Sink";
      const program_identity::ProgramIdentity resolved = isSink
          ? program_identity::ProgramIdentity{.displayName = audioDeviceLabel(node)}
          : program_identity::resolve(node, player);
      const std::string& resolvedAppName = resolved.displayName;
      program_identity::logDesktopEntryMatchIfChanged(m_desktopMatchLogKey, node.id, resolved.desktop);
      program_identity::logResolutionIfChanged(
          m_programResolutionLogKey, node, player, resolvedAppName, mprisPlayerCount
      );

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
      const auto& id = resolved.desktop ? resolved.desktop->id : node.applicationId;
      const std::string_view desktopIcon =
          resolved.desktop ? std::string_view(resolved.desktop->icon) : std::string_view{};
      if (m_appId != id || m_desktopIcon != desktopIcon || m_iconCandidates != names) {
        m_appId = id;
        m_desktopIcon = desktopIcon;
        m_iconCandidates = std::move(names);
        m_iconDirty = true;
      }
    }

    std::uint32_t id() const noexcept { return m_id; }
    bool dragging() const noexcept { return m_slider != nullptr && m_slider->dragging(); }

  private:
    PipeWireService* m_audio = nullptr;
    std::uint32_t m_id = 0;

    Image* m_icon = nullptr;
    float m_iconSize = 0.0F;
    Label* m_appNameLabel = nullptr;
    Label* m_subtitleLabel = nullptr;

    AppIconState m_iconState;
    bool m_iconDirty = true;
    std::string m_appId;
    std::string m_desktopIcon;
    std::string m_lastIconPath;
    std::vector<std::string> m_iconCandidates;
    std::string m_programResolutionLogKey;
    std::string m_desktopMatchLogKey;

    Slider* m_slider = nullptr;
    Label* m_valueLabel = nullptr;
    Button* m_muteButton = nullptr;
    Button* m_routingButton = nullptr;

    bool m_syncing = false;
    bool m_muted = false;

    std::function<void(float)> m_onQueueVolume;
    std::function<void()> m_onCommitVolume;
    std::function<void(Node*)> m_onRoutingMenuRequested;
  };

  std::vector<AudioNode> sortedDevices(const std::vector<AudioNode>& devices) {
    std::vector<AudioNode> sorted = devices;
    std::ranges::sort(sorted, [](const AudioNode& a, const AudioNode& b) {
      const std::string& left = !a.description.empty() ? a.description : a.name;
      const std::string& right = !b.description.empty() ? b.description : b.name;
      if (left != right) {
        return left < right;
      }
      return a.id < b.id;
    });
    return sorted;
  }

} // namespace

AudioTab::AudioTab(
    PipeWireService* audio, EasyEffectsService* easyEffects, MprisService* mpris, ConfigService* config,
    WaylandConnection* wayland, RenderContext* renderContext
)
    : m_audio(audio), m_easyEffects(easyEffects), m_mpris(mpris), m_config(config), m_wayland(wayland),
      m_renderContext(renderContext) {
  m_appIconColorizeConn =
      shellAppIconColorizationChanged().connect([] { PanelManager::instance().requestUpdateOnly(); });
}

AudioTab::~AudioTab() = default;

void AudioTab::openDeviceMenu(DeviceVolumeRowState& row, const DeviceMenuModel& menu) {
  if (m_deviceMenuPopup == nullptr || m_audio == nullptr) {
    return;
  }

  const AudioState& state = m_audio->state();

  const std::uint32_t defaultDeviceId = menu.defaultDeviceId(state);
  auto items = availableDevices(menu.devices(state), defaultDeviceId)
      | std::views::transform([&](const AudioNode& node) {
                 return DeviceMenuItem{
                     .id = node.id,
                     .label = audioDeviceLabel(node),
                     .selected = node.id == defaultDeviceId,
                 };
               })
      | std::ranges::to<std::vector>();
  showAudioMenu(
      *m_deviceMenuPopup, *row.menuButton, contentScale(), buildDeviceMenuEntries(std::move(items)), menu.activate
  );
}

void AudioTab::openProgramRoutingMenu(Node* anchor, std::uint32_t programStreamId) {
  if (m_deviceMenuPopup == nullptr || m_audio == nullptr || anchor == nullptr) {
    return;
  }

  const AudioState& state = m_audio->state();
  const auto stream = std::ranges::find(state.programOutputs, programStreamId, &AudioNode::id);
  if (stream == state.programOutputs.end()) {
    return;
  }

  auto items = availableDevices(state.sinks, state.defaultSinkId)
      | std::views::transform([&](const AudioNode& sink) {
                 return DeviceMenuItem{
                     .id = sink.id,
                     .label = audioDeviceLabel(sink),
                     .selected = stream->routePinned && sink.id == stream->routeSinkId,
                 };
               })
      | std::ranges::to<std::vector>();

  // Entry id 0 clears the route: the stream follows the default sink again.
  std::vector<ContextMenuControlEntry> entries{
      ContextMenuControlEntry{
          .id = 0,
          .label = i18n::tr("control-center.audio.default-device"),
          .checkmark = true,
          .toggleState = stream->routePinned ? 0 : 1,
      },
      ContextMenuControlEntry{.separator = true},
  };
  std::ranges::move(buildDeviceMenuEntries(std::move(items)), std::back_inserter(entries));

  showAudioMenu(
      *m_deviceMenuPopup, *anchor, contentScale(), std::move(entries),
      [this, programStreamId](std::uint32_t id) { m_audio->moveProgramOutput(programStreamId, id); }
  );
}

bool AudioTab::dragging() const noexcept {
  if ((m_outputDeviceVolume.slider != nullptr && m_outputDeviceVolume.slider->dragging())
      || (m_inputDeviceVolume.slider != nullptr && m_inputDeviceVolume.slider->dragging())) {
    return true;
  }
  return std::ranges::any_of(m_programRows, [](Flex* row) { return static_cast<ProgramVolumeRow*>(row)->dragging(); });
}

bool AudioTab::dismissTransientUi() {
  if (m_deviceMenuPopup == nullptr || !m_deviceMenuPopup->isOpen()) {
    return false;
  }
  m_deviceMenuPopup->close();
  return true;
}

std::unique_ptr<Flex> AudioTab::createDeviceVolumeRow(DeviceVolumeRowSpec row) {
  const float scale = contentScale();
  auto device = ui::button({
      .out = &row.state.menuButton,
      .controlHeight = Style::controlHeightLg * scale,
      .enabled = false,
      .contentAlign = ButtonContentAlign::Start,
      .variant = ButtonVariant::Ghost,
      .padding = 0,
      .gap = Style::spaceSm * scale,
      .onClick = [this, state = &row.state, menu = row.deviceMenu] {
        if (!dismissTransientUi()) {
          openDeviceMenu(*state, menu);
        }
      },
  });
  device->setHoverSuppressed(true);
  device->addChild(levelLabels(
      scale, {.text = i18n::tr(row.devicePrefixKey)},
      {.out = &row.state.deviceLabel, .ellipsize = TextEllipsize::Middle}
  ));
  device->addChild(
      ui::glyph(
          {.glyph = "chevron-down",
           .glyphSize = Style::baseGlyphSize * scale,
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
      )
  );

  auto slider = levelSlider(
      scale, &row.state.slider, sliderMaximum(),
      [this, state = &row.state, queueVolume = row.queueVolume](double value) {
        if (state->syncing || !m_audio) {
          return;
        }
        state->volumeDebounceTimer.stop();
        queueVolume(static_cast<float>(value));
        flushPendingVolumes();
        state->valueLabel->setText(std::format("{:.0f}%", value * 100));
      },
      [this, state = &row.state] {
        state->volumeDebounceTimer.stop();
        flushPendingVolumes();
      }
  );

  return ui::column(
      {.align = FlexAlign::Stretch, .gap = Style::spaceXs * scale, .flexGrow = 1.0F}, std::move(device),
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceMd * scale},
          iconButton(
              scale, std::string(row.muteGlyph),
              [this, toggleMute = row.toggleMute] {
                if (m_audio) {
                  toggleMute();
                }
              },
              &row.state.muteButton
          ),
          std::move(slider), levelPercent(scale, &row.state.valueLabel)
      ),
      ui::row(
          {
              .out = &row.state.effectsProfileRow,
              .align = FlexAlign::Center,
              .gap = Style::spaceSm * scale,
              .visible = false,
              .participatesInLayout = false,
          },
          ui::label({
              .text = i18n::tr("control-center.audio.effects-profile") + ":",
              .font = {.size = Style::fontSizeCaption * scale},
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          }),
          ui::select({
              .out = &row.state.effectsProfileSelect,
              .placeholder = i18n::tr("control-center.audio.choose-effects-profile"),
              .fontSize = Style::fontSizeCaption * scale,
              .controlHeight = Style::controlHeightSm * scale,
              .horizontalPadding = Style::spaceSm * scale,
              .glyphSize = Style::fontSizeBody * scale,
              .notifyOnReselect = true,
              .enabled = false,
              .surfaceOpacity = panelCardOpacity(),
              .height = Style::controlHeightSm * scale,
              .flexGrow = 1.0F,
          })
      )
  );
}

std::unique_ptr<Flex> AudioTab::create() {
  const float scale = contentScale();

  auto devices = ui::row(
      {.align = FlexAlign::Stretch, .gap = Style::spaceLg * scale},
      createDeviceVolumeRow({
          .state = m_outputDeviceVolume,
          .deviceMenu =
              {
                  .devices = [](const AudioState& state) -> std::span<const AudioNode> { return state.sinks; },
                  .defaultDeviceId = [](const AudioState& state) { return state.defaultSinkId; },
                  .activate = [this](std::uint32_t id) { m_audio->setDefaultSink(id); },
              },
          .devicePrefixKey = "control-center.audio.output-device-prefix",
          .muteGlyph = "volume",
          .queueVolume =
              [this](float value) {
                const AudioNode* sink = m_audio != nullptr ? m_audio->defaultSink() : nullptr;
                m_pendingSinkId = sink != nullptr ? sink->id : 0;
                m_pendingSinkVolume = std::clamp(value, 0.0F, sliderMaximum());
              },
          .toggleMute =
              [this] {
                const AudioNode* sink = m_audio->defaultSink();
                if (sink == nullptr) {
                  return;
                }

                m_audio->setSinkMuted(sink->id, !sink->muted);
                PanelManager::instance().refresh();
              },
      }),
      ui::separator({}),
      createDeviceVolumeRow({
          .state = m_inputDeviceVolume,
          .deviceMenu =
              {
                  .devices = [](const AudioState& state) -> std::span<const AudioNode> { return state.sources; },
                  .defaultDeviceId = [](const AudioState& state) { return state.defaultSourceId; },
                  .activate = [this](std::uint32_t id) { m_audio->setDefaultSource(id); },
              },
          .devicePrefixKey = "control-center.audio.input-device-prefix",
          .muteGlyph = "microphone",
          .queueVolume =
              [this](float value) {
                const AudioNode* source = m_audio != nullptr ? m_audio->defaultSource() : nullptr;
                m_pendingSourceId = source != nullptr ? source->id : 0;
                m_pendingSourceVolume = std::clamp(value, 0.0F, sliderMaximum());
              },
          .toggleMute =
              [this] {
                const AudioNode* source = m_audio->defaultSource();
                if (source == nullptr) {
                  return;
                }

                m_audio->setSourceMuted(source->id, !source->muted);
                PanelManager::instance().refresh();
              },
      })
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

  auto programScroll = ui::scrollView({
      .out = &m_programScroll,
      .contentScale = scale,
      .scrollbarVisible = true,
      .viewportPaddingH = 0.0F,
      .viewportPaddingV = 0.0F,
      .flexGrow = 1.0F,
      .configure = [](ScrollView& scroll) {
        scroll.clearFill();
        scroll.clearBorder();
      },
  });

  m_programList = programScroll->content();
  m_programList->setDirection(FlexDirection::Vertical);
  m_programList->setAlign(FlexAlign::Stretch);
  m_programList->setGap(Style::spaceSm * scale);

  tab->addChild(std::move(programScroll));

  if (m_wayland != nullptr && m_renderContext != nullptr) {
    m_deviceMenuPopup = std::make_unique<ContextMenuPopup>(*m_wayland, *m_renderContext);
  }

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
  rebuildProgramVolumes(renderer);
  syncEffectsProfileControls();
  syncProgramVolumeRows();

  const float maximum = sliderMaximum();
  auto syncDevice = [maximum](
                        DeviceVolumeRowState& row, const AudioNode* device, bool canChoose, bool input,
                        std::uint32_t pendingId, float pendingVolume
                    ) {
    const std::string name = device ? audioDeviceLabel(*device) : "";
    row.menuButton->setEnabled(canChoose);
    row.menuButton->setTooltip(name);
    if (device) {
      row.deviceLabel->setText(name);
    } else if (canChoose) {
      row.deviceLabel->setText(
          i18n::tr(input ? "control-center.audio.no-input-selected" : "control-center.audio.no-output-selected")
      );
    } else {
      row.deviceLabel->setText(
          i18n::tr(input ? "control-center.audio.no-input-devices" : "control-center.audio.no-output-devices")
      );
    }
    const bool available = device && device->available;
    const bool muted = available && device->muted;
    row.muteButton->setEnabled(available);
    row.muteButton->setGlyph(input ? (muted ? "microphone-off" : "microphone") : (muted ? "volume-off" : "volume"));
    row.slider->setEnabled(available);
    row.slider->setOpacity(muted ? 0.45F : 1.0F);
    if (row.slider->dragging()) {
      return;
    }

    float volume = available ? std::max(0.0F, device->volume) : 0.0F;
    if (available && pendingId == device->id && pendingVolume >= 0.0F) {
      volume = pendingVolume;
    }
    // The label also reports levels above the configured slider range.
    row.syncing = true;
    row.slider->setRange(0.0F, maximum);
    row.slider->setValue(std::min(volume, maximum));
    row.syncing = false;
    row.valueLabel->setText(available ? std::format("{:.0f}%", volume * 100) : "—");
  };
  syncDevice(
      m_outputDeviceVolume, m_audio ? m_audio->defaultSink() : nullptr, m_audio && !m_audio->state().sinks.empty(),
      false, m_pendingSinkId, m_pendingSinkVolume
  );
  syncDevice(
      m_inputDeviceVolume, m_audio ? m_audio->defaultSource() : nullptr, m_audio && !m_audio->state().sources.empty(),
      true, m_pendingSourceId, m_pendingSourceVolume
  );
}

void AudioTab::onClose() {
  flushPendingVolumes(true);
  flushPendingProgramVolumes();
  m_outputDeviceVolume.volumeDebounceTimer.stop();
  m_inputDeviceVolume.volumeDebounceTimer.stop();
  m_programSinkDebounceTimer.stop();
  m_rootLayout = nullptr;
  m_outputDeviceVolume = {};
  m_inputDeviceVolume = {};
  m_lastEffectsProfileListKey.clear();
  m_programScroll = nullptr;
  m_programList = nullptr;
  m_programRows.clear();
  m_lastProgramListKey.clear();
  m_lastProgramSliderMax = -1.0F;
  m_deviceMenuPopup.reset();
  m_pendingSinkId = 0;
  m_pendingSourceId = 0;
  m_pendingSinkVolume = -1.0F;
  m_pendingSourceVolume = -1.0F;
  m_pendingProgramSinkId = 0;
  m_pendingProgramSinkVolume = -1.0F;
  m_lastSentSinkVolume = -1.0F;
  m_lastSentSourceVolume = -1.0F;
  m_lastSinkCommitAt = {};
  m_lastSourceCommitAt = {};
}

void AudioTab::syncEffectsProfileControls() {
  const auto outputProfiles = m_easyEffects != nullptr ? m_easyEffects->effectsProfiles(AudioEffectsProfileKind::Output)
                                                       : std::vector<std::string>{};
  const auto inputProfiles = m_easyEffects != nullptr ? m_easyEffects->effectsProfiles(AudioEffectsProfileKind::Input)
                                                      : std::vector<std::string>{};
  const std::string activeOutput =
      m_easyEffects != nullptr ? m_easyEffects->activeEffectsProfile(AudioEffectsProfileKind::Output) : std::string{};
  const std::string activeInput =
      m_easyEffects != nullptr ? m_easyEffects->activeEffectsProfile(AudioEffectsProfileKind::Input) : std::string{};

  std::string key = activeOutput;
  key.push_back('\n');
  for (const auto& profile : outputProfiles) {
    key += profile;
    key.push_back('\n');
  }
  key += "---input---\n";
  key += activeInput;
  key.push_back('\n');
  for (const auto& profile : inputProfiles) {
    key += profile;
    key.push_back('\n');
  }

  if (key == m_lastEffectsProfileListKey) {
    return;
  }

  m_lastEffectsProfileListKey = std::move(key);

  auto syncDirection = [this](
                           const std::vector<std::string>& profiles, const std::string& active, Flex* row,
                           Select* select, AudioEffectsProfileKind kind
                       ) {
    if (row == nullptr || select == nullptr) {
      return;
    }
    const bool hasProfiles = !profiles.empty();
    row->setVisible(hasProfiles);
    row->setParticipatesInLayout(hasProfiles);
    select->setEnabled(hasProfiles);
    select->setOnSelectionChanged(nullptr);
    select->setOptions(profiles);
    if (!hasProfiles) {
      select->clearSelection();
      return;
    }

    const auto selected = std::ranges::find(profiles, active);
    if (selected != profiles.end()) {
      select->setSelectedIndex(static_cast<std::size_t>(std::distance(profiles.begin(), selected)));
    } else {
      select->clearSelection();
    }

    select->setOnSelectionChanged([this, kind](std::size_t /*index*/, std::string_view profile) {
      if (m_easyEffects == nullptr || profile.empty()) {
        return;
      }
      if (!m_easyEffects->loadEffectsProfile(kind, profile)) {
        m_lastEffectsProfileListKey.clear();
      }
      PanelManager::instance().refresh();
    });
  };

  syncDirection(
      outputProfiles, activeOutput, m_outputDeviceVolume.effectsProfileRow, m_outputDeviceVolume.effectsProfileSelect,
      AudioEffectsProfileKind::Output
  );
  syncDirection(
      inputProfiles, activeInput, m_inputDeviceVolume.effectsProfileRow, m_inputDeviceVolume.effectsProfileSelect,
      AudioEffectsProfileKind::Input
  );
}

void AudioTab::rebuildProgramVolumes(Renderer& renderer) {
  uiAssertNotRendering("AudioTab::rebuildProgramVolumes");
  if (m_programList == nullptr) {
    return;
  }

  const float scale = contentScale();
  const float sliderMax = sliderMaximum();
  const float sliderMaxAbs = std::abs(sliderMax - m_lastProgramSliderMax);

  auto identityKey = [](const std::vector<AudioNode>& devices) -> std::string {
    std::string key;
    const auto sorted = sortedDevices(devices);
    key.reserve(sorted.size() * 48);
    for (const auto& node : sorted) {
      key += std::to_string(node.id);
      key.push_back(':');
      key += node.applicationId;
      key.push_back(':');
      key += node.applicationBinary;
      key.push_back(':');
      key += node.applicationName;
      key.push_back('\n');
    }
    return key;
  };

  const bool connected = m_audio && m_audio->coreHandle();
  const std::string nextKey = connected ? identityKey(m_audio->state().programOutputs) : "unavailable_program_outputs";

  if (nextKey == m_lastProgramListKey && sliderMaxAbs < 0.0001F) {
    return;
  }

  while (!m_programList->children().empty()) {
    m_programList->removeChild(m_programList->children().front().get());
  }
  m_programRows.clear();

  if (!connected || m_audio->state().programOutputs.empty()) {
    m_programList->addChild(
        ui::label(
            {.text = i18n::tr(
                 connected ? "control-center.audio.no-application-audio" : "control-center.audio.unavailable-title"
             ),
             .font = {.size = Style::fontSizeBody * scale},
             .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
        )
    );
  } else {
    const auto& state = m_audio->state();
    const auto players = allMprisPlayers(m_mpris);
    for (const auto& sink : sortedDevices(state.programOutputs)) {
      const MprisPlayerInfo* player = program_identity::findMatchingPlayer(players, sink);
      auto row = std::make_unique<ProgramVolumeRow>(
          m_audio, sink.id, sliderMax, scale,
          [this, sinkId = sink.id](float value) { queueProgramSinkVolume(sinkId, value); },
          [this] { flushPendingProgramVolumes(); }
      );
      row->syncFromNode(sink, player, sliderMax, players.size());
      row->setRoutingMenuRequestedCallback([this, streamId = sink.id](Node* anchor) {
        if (!dismissTransientUi()) {
          openProgramRoutingMenu(anchor, streamId);
        }
      });
      m_programRows.push_back(row.get());
      m_programList->addChild(std::move(row));
    }
  }

  m_programList->layout(renderer);
  m_lastProgramListKey = nextKey;
  m_lastProgramSliderMax = sliderMax;
}

void AudioTab::syncProgramVolumeRows() {
  if (m_audio == nullptr || m_programRows.empty()) {
    return;
  }

  const AudioState& state = m_audio->state();
  const float sliderMax = sliderMaximum();
  const std::vector<MprisPlayerInfo> players = allMprisPlayers(m_mpris);

  std::unordered_map<std::uint32_t, const AudioNode*> outputsById;
  outputsById.reserve(state.programOutputs.size());
  for (const auto& s : state.programOutputs) {
    outputsById.emplace(s.id, &s);
  }

  const auto tint = m_config != nullptr
      ? effectiveShellAppIconColorizationTint(m_config->config().shell, m_config->config().audio.colorizeIcons)
      : std::nullopt;
  for (Flex* node : m_programRows) {
    auto* row = static_cast<ProgramVolumeRow*>(node);
    row->setIconColorization(tint);
    const auto it = outputsById.find(row->id());
    if (it == outputsById.end()) {
      continue;
    }
    const MprisPlayerInfo* player = program_identity::findMatchingPlayer(players, *it->second);
    row->syncFromNode(*it->second, player, sliderMax, players.size());
  }
}

void AudioTab::queueProgramSinkVolume(std::uint32_t id, float value) {
  if (m_audio == nullptr || id == 0) {
    return;
  }

  const float sliderMax = sliderMaximum();
  m_pendingProgramSinkId = id;
  m_pendingProgramSinkVolume = std::clamp(value, 0.0F, sliderMax);

  m_programSinkDebounceTimer.stop();
  m_programSinkDebounceTimer.start(kVolumeCommitInterval, [this] { flushPendingProgramVolumes(); });
}

void AudioTab::flushPendingProgramVolumes() {
  if (m_audio == nullptr) {
    m_programSinkDebounceTimer.stop();
    m_pendingProgramSinkId = 0;
    m_pendingProgramSinkVolume = -1.0F;
    return;
  }

  const float sliderMax = sliderMaximum();

  if (m_pendingProgramSinkVolume >= 0.0F && m_pendingProgramSinkId != 0) {
    const auto sinkId = m_pendingProgramSinkId;
    const float volume = std::clamp(m_pendingProgramSinkVolume, 0.0F, sliderMax);
    m_audio->setProgramOutputVolume(sinkId, volume);
  }
  m_programSinkDebounceTimer.stop();
  m_pendingProgramSinkId = 0;
  m_pendingProgramSinkVolume = -1.0F;
}

float AudioTab::sliderMaximum() const { return m_config ? maxAudioVolume(m_config->config().audio) : 1.0F; }

void AudioTab::flushPendingVolumes(bool force) {
  if (m_audio == nullptr) {
    m_outputDeviceVolume.volumeDebounceTimer.stop();
    m_inputDeviceVolume.volumeDebounceTimer.stop();
    m_pendingSinkId = 0;
    m_pendingSourceId = 0;
    m_pendingSinkVolume = -1.0F;
    m_pendingSourceVolume = -1.0F;
    return;
  }

  const float sliderMax = sliderMaximum();
  const bool outputDragging = m_outputDeviceVolume.slider != nullptr && m_outputDeviceVolume.slider->dragging();
  const bool inputDragging = m_inputDeviceVolume.slider != nullptr && m_inputDeviceVolume.slider->dragging();
  const auto now = std::chrono::steady_clock::now();

  if (m_pendingSinkVolume >= 0.0F) {
    m_pendingSinkVolume = std::clamp(m_pendingSinkVolume, 0.0F, sliderMax);
  }
  if (m_pendingSourceVolume >= 0.0F) {
    m_pendingSourceVolume = std::clamp(m_pendingSourceVolume, 0.0F, sliderMax);
  }

  if (m_pendingSinkVolume >= 0.0F) {
    const std::uint32_t sinkId = m_pendingSinkId;
    bool shouldSendSink = force;
    if (!shouldSendSink && sinkId != 0) {
      const float delta = std::abs(m_pendingSinkVolume - m_lastSentSinkVolume);
      shouldSendSink = delta >= 0.0001F;
    }
    if (shouldSendSink && !force && outputDragging) {
      const auto nextSendAt = m_lastSinkCommitAt + kVolumeCommitInterval;
      if (now < nextSendAt) {
        m_outputDeviceVolume.volumeDebounceTimer.start(
            std::chrono::duration_cast<std::chrono::milliseconds>(nextSendAt - now), [this] { flushPendingVolumes(); }
        );
        shouldSendSink = false;
      }
    }
    if (sinkId != 0 && shouldSendSink) {
      m_audio->setSinkVolume(sinkId, m_pendingSinkVolume);
      m_audio->emitVolumePreview(false, sinkId, m_pendingSinkVolume);
      m_lastSentSinkVolume = m_pendingSinkVolume;
      m_lastSinkCommitAt = std::chrono::steady_clock::now();
    }
    if (force || !outputDragging) {
      m_pendingSinkId = 0;
      m_pendingSinkVolume = -1.0F;
      m_outputDeviceVolume.volumeDebounceTimer.stop();
    }
  }

  if (m_pendingSourceVolume >= 0.0F) {
    const std::uint32_t sourceId = m_pendingSourceId;
    bool shouldSendSource = force;
    if (!shouldSendSource && sourceId != 0) {
      const float delta = std::abs(m_pendingSourceVolume - m_lastSentSourceVolume);
      shouldSendSource = delta >= 0.0001F;
    }
    if (shouldSendSource && !force && inputDragging) {
      const auto nextSendAt = m_lastSourceCommitAt + kVolumeCommitInterval;
      if (now < nextSendAt) {
        m_inputDeviceVolume.volumeDebounceTimer.start(
            std::chrono::duration_cast<std::chrono::milliseconds>(nextSendAt - now), [this] { flushPendingVolumes(); }
        );
        shouldSendSource = false;
      }
    }
    if (sourceId != 0 && shouldSendSource) {
      m_audio->setSourceVolume(sourceId, m_pendingSourceVolume);
      m_audio->emitVolumePreview(true, sourceId, m_pendingSourceVolume);
      m_lastSentSourceVolume = m_pendingSourceVolume;
      m_lastSourceCommitAt = std::chrono::steady_clock::now();
    }
    if (force || !inputDragging) {
      m_pendingSourceId = 0;
      m_pendingSourceVolume = -1.0F;
      m_inputDeviceVolume.volumeDebounceTimer.stop();
    }
  }
}
