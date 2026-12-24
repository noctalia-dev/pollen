#pragma once

#include "shell/desktop/desktop_widget.h"
#include "shell/media/media_player.h"
#include "ui/palette.h"

#include <string>
#include <unordered_map>
#include <vector>

class HttpClient;
class Image;
class MprisService;
class PipeWireSpectrum;

class DesktopMediaPlayerWidget : public DesktopWidget {
public:
  struct Options {
    bool vertical = false;
    ColorSpec color = colorSpecFromRole(ColorRole::OnSurface);
    bool shadow = true;
    bool hideWhenNoMedia = false;
    bool albumArtBackground = false;
    int albumArtBlur = 24;
    bool audioVisualizer = false;
  };

  DesktopMediaPlayerWidget(MprisService* mpris, HttpClient* httpClient, PipeWireSpectrum* spectrum, Options options);

  void create() override;
  void layout(Renderer& renderer) override;
  bool needsFrameTick() const override { return m_player.needsFrameTick(); }
  void onFrameTick(float deltaMs, Renderer& renderer) override;
  void setEditorPreview(bool enabled) noexcept override;
  bool applySetting(
      const std::string& key, const WidgetSettingValue& value,
      const std::unordered_map<std::string, WidgetSettingValue>& allSettings, Renderer& renderer
  ) override;

private:
  void doLayout(Renderer& renderer) override;
  void doUpdate(Renderer& renderer) override;
  std::vector<Label*> fontLabels() const override { return m_player.labels(); }
  void layoutBackdrop(Renderer& renderer);
  void syncVisibility();

  MprisService* m_mpris;
  MediaPlayer m_player;
  Options m_options;
  bool m_editorPreview = false;
  Image* m_backdrop = nullptr;
};
