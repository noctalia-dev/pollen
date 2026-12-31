#pragma once

#include "render/animation/animation_manager.h"
#include "render/scene/input_dispatcher.h"
#include "shell/notification/card.h"
#include "shell/notification/style.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class LayerSurface;
class Node;
class RenderContext;
class WaylandConnection;
struct KeyboardEvent;
struct LayerSurfaceConfig;
struct PointerEvent;
struct WaylandOutput;
struct wl_output;

inline constexpr auto kExitStall = std::chrono::milliseconds(250);

// The toasts on one output: the layer surface, its scene, the cards with their animations, and input.
// Cards are addressed by notification id; the owner decides which are shown and where.
class ToastSurface {
public:
  struct Callbacks {
    // The scene was replaced and has no cards.
    std::function<void(ToastSurface& surface)> cardsLost;
    // The pointer left the surface; card hover callbacks follow.
    std::function<void(ToastSurface& surface)> pointerLeft;
    std::function<void(std::uint32_t id)> cardRevealed;
    std::function<void(std::uint32_t id, float remaining)> countdownTick;
    std::function<void(std::uint32_t id)> countdownFinished;
  };

  // `cards` and `callbacks` must outlive the surface.
  ToastSurface(
      WaylandConnection& wayland, RenderContext& renderContext, ConfigService& config, ToastCardBuilder& cards,
      const Callbacks& callbacks
  );
  ~ToastSurface();

  ToastSurface(const ToastSurface&) = delete;
  ToastSurface& operator=(const ToastSurface&) = delete;

  [[nodiscard]] bool initialize(const WaylandOutput& output, LayerSurfaceConfig config);
  // Ends animations, hover and focus. Runs card callbacks, so all surfaces shut down before any is destroyed.
  void shutDown();

  wl_output* output() const noexcept { return m_output; }
  LayerSurface& layer() const noexcept { return *m_surface; }
  // False until the first frame; cardsLost follows then.
  bool hasScene() const noexcept { return m_sceneRoot != nullptr; }
  void requestRebuild();

  // nullptr when this surface does not show the notification.
  const ToastCard* findCard(std::uint32_t id) const;
  // Creates the card, invisible until revealCard(). Call finishCards() once it is set up.
  void addCard(const ToastContent& content);
  // Replaces the card with one for the new content, keeping none of its state.
  void rebuildCard(const ToastContent& content);
  // Shows the card at `y`, animating from the given reveal up to fully open.
  void revealCard(std::uint32_t id, float from, float y);
  void slideCard(std::uint32_t id, float y);
  void flashCard(std::uint32_t id);
  // Animates the card out and stops its countdown; it stays until removeCard().
  void dismissCard(std::uint32_t id, std::function<void()> onDone);
  bool exitStalled(std::uint32_t id, Animation::Clock::time_point now) const;
  void removeCard(std::uint32_t id);
  // Updates the input region and hover after cards were added or rebuilt.
  void finishCards();

  void setProgress(std::uint32_t id, float remaining);
  void startCountdown(std::uint32_t id, float remaining, int durationMs);
  void stopCountdown(std::uint32_t id);

  void enterReplyMode(std::uint32_t id);
  // Drops reply focus when a press lands outside the reply field, on this or another surface.
  void clearReplyFocusOnPress(const PointerEvent& event);
  bool onPointerEvent(const PointerEvent& event);
  // Only the focused reply field takes keys.
  bool onKeyboardEvent(const KeyboardEvent& event);

private:
  struct CardState {
    std::uint32_t id = 0;
    ToastCard card;
    AnimationManager::Id countdownAnimId = 0;
    AnimationManager::Id revealAnimId = 0;
    AnimationManager::Id slideAnimId = 0;
    float reveal = 0.0F;
    float baseY = 0.0F;
    std::function<void()> onDismissed;
    Animation::Clock::time_point lastExitSample{};
    bool replyMode = false;
  };

  CardState* find(std::uint32_t id);
  void animateReveal(CardState& state, float target);
  void buildCard(CardState& state, const ToastContent& content);
  void prepareFrame(bool needsLayout);
  void buildScene(std::uint32_t width, std::uint32_t height);
  void updateInputRegion();
  void syncKeyboardInteractivity();
  bool replyFieldFocused() const;
  void clearReplyFocus();
  ToastStyle style() const;

  WaylandConnection& m_wayland;
  RenderContext& m_renderContext;
  ConfigService& m_config;
  ToastCardBuilder& m_builder;
  const Callbacks& m_callbacks;
  wl_output* m_output = nullptr;

  std::unique_ptr<LayerSurface> m_surface;
  // Declaration order matters: m_sceneRoot must be destroyed before `m_animations`,
  // because ~Node() calls cancelForOwner() on its AnimationManager.
  AnimationManager m_animations;
  std::unique_ptr<Node> m_sceneRoot;
  InputDispatcher m_input;
  std::vector<CardState> m_cards;
  bool m_pointerInside = false;
  float m_lastPointerX = 0.0F;
  float m_lastPointerY = 0.0F;
  bool m_rebuildRequested = false;
  float m_sceneRenderScale = 0.0F;
};
