#pragma once

#include "core/timer_manager.h"
#include "dbus/mpris/mpris_service.h"
#include "render/scene/node.h"
#include "ui/palette.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

class AudioVisualizer;
class Button;
class Flex;
class Glyph;
class HttpClient;
class Image;
class Label;
class PipeWireSpectrum;
class Renderer;
class Slider;

// Artwork, track, seek bar, controls and audio wave of the active MPRIS player. The host owns the surface: it forwards
// layout, update and frame ticks, and schedules them through Host.
class MediaPlayer {
public:
  enum class Presentation { Widget, Panel };

  struct Host {
    // Player state changed: run update() and layout().
    std::function<void()> refresh;
    // Playback advanced: run update() and repaint.
    std::function<void()> advance;
    std::function<void()> requestLayout;
    std::function<void()> requestFrameTick;
  };

  MediaPlayer(MprisService* mpris, HttpClient* httpClient, PipeWireSpectrum* spectrum, Host host);
  ~MediaPlayer();
  MediaPlayer(const MediaPlayer&) = delete;
  MediaPlayer& operator=(const MediaPlayer&) = delete;

  // The caller owns the returned tree and calls reset() before destroying it.
  std::unique_ptr<Flex> create(float scale, Presentation presentation = Presentation::Widget);
  void reset();

  // Size at scale 1 that shows the artwork in full.
  static LayoutSize naturalSize(bool vertical);
  void setScale(float scale);
  // Vertical puts the artwork above the track instead of beside it.
  void setVertical(bool vertical);
  void setTextColor(const ColorSpec& color);
  void setTextShadow(bool shadow);
  // Null until create().
  std::vector<Label*> labels() const;
  // Local file of the shown artwork, or empty.
  const std::string& artworkPath() const noexcept { return m_artPath; }
  const std::optional<MprisPlayerInfo>& displayedPlayer() const noexcept { return m_lastPlayer; }

  void layout(Renderer& renderer, float width, float height);
  // Place the wave in the coordinates of the created root, after layout(). It rises from `bottom`, which can lie
  // outside the root when the host lets it bleed through its padding.
  void placeVisualizer(float x, float bottom, float width);
  void update(Renderer& renderer);
  // Whether the wave is still moving or waiting to fade out.
  bool needsFrameTick() const;
  // Returns whether the wave changed and needs a repaint.
  bool onFrameTick(float deltaMs);

  // Only an active player follows playback and listens to the audio spectrum.
  void setActive(bool active);
  void setVisualizerEnabled(bool enabled);

private:
  using Clock = std::chrono::steady_clock;

  struct View {
    Flex* root = nullptr;
    Flex* header = nullptr;
    Flex* artworkFrame = nullptr;
    Glyph* artworkGlyph = nullptr;
    Image* artwork = nullptr;
    Flex* track = nullptr;
    Flex* names = nullptr;
    Label* title = nullptr;
    Label* artist = nullptr;
    Label* album = nullptr;
    AudioVisualizer* visualizer = nullptr;
    Slider* progress = nullptr;
    Label* elapsed = nullptr;
    Label* duration = nullptr;
    Flex* controls = nullptr;
    Button* shuffle = nullptr;
    Button* previous = nullptr;
    Button* play = nullptr;
    Button* next = nullptr;
    Button* repeat = nullptr;
  };

  struct Seek {
    std::string busName;
    std::int64_t targetUs = 0;
    Clock::time_point until;
  };

  // The position on screen, kept to bridge gaps and stale values in what players report.
  struct Displayed {
    std::string busName;
    std::string trackSignature;
    std::string playbackStatus;
    std::int64_t positionUs = 0;
    std::int64_t lengthUs = 0;
    Clock::time_point sampledAt;
  };

  std::unique_ptr<Flex> createControls();
  std::unique_ptr<Button>
  controlButton(Button** out, std::string_view glyph, std::function<void(MprisService&)> action);
  void scrollOnHover(Label& label);
  void applyScale();
  void showPlayer(Renderer& renderer, const MprisPlayerInfo& player, Clock::time_point now);
  void showArtwork(Renderer& renderer, const MprisPlayerInfo& player);
  void showProgress(const MprisPlayerInfo& player, Clock::time_point now);
  void showIdle(Renderer& renderer);
  void defer(std::function<void(MprisService&)> action);
  void holdSeek(double seconds);
  void commitSeek();
  void pullSpectrum();
  void setBadApple(bool enabled);
  void syncVisualizer();

  MprisService* m_mpris;
  HttpClient* m_httpClient;
  PipeWireSpectrum* m_spectrum;
  Host m_host;

  float m_scale = 1.0F;
  Presentation m_presentation = Presentation::Widget;
  bool m_vertical = false;
  bool m_active = false;
  bool m_visualizerEnabled = true;
  // Faded in, or on the way there.
  bool m_visualizerShown = false;
  bool m_badApple = false;
  std::uint64_t m_spectrumListenerId = 0;

  View m_view;
  Displayed m_displayed;
  std::optional<Seek> m_seek;
  // Players can report the old position for a while after a seek.
  Clock::time_point m_settleUntil;
  bool m_syncingProgress = false;
  std::string m_artUrl;
  std::string m_artPath;
  std::unordered_set<std::string> m_pendingArtDownloads;
  std::optional<MprisPlayerInfo> m_lastPlayer;
  Clock::time_point m_lastPlayerSeenAt;
  Timer m_progressTimer;
  // Deferred callbacks hold a weak reference, so they stop when the player is destroyed.
  std::shared_ptr<void> m_lifetime = std::make_shared<int>(0);
};
