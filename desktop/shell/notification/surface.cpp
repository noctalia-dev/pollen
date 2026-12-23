#include "shell/notification/surface.h"

#include "config/config_service.h"
#include "core/log.h"
#include "core/ui_phase.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "render/scene/input_area.h"
#include "shell/tooltip/tooltip_manager.h"
#include "shell/wayland/layer_surface.h"
#include "ui/builders.h"
#include "ui/style.h"
#include "wayland/surface.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

  constexpr Logger kLog("notification");

  bool isWithin(const Node* node, const Node* ancestor) {
    for (; node != nullptr; node = node->parent()) {
      if (node == ancestor) {
        return true;
      }
    }
    return false;
  }

} // namespace

ToastSurface::ToastSurface(
    WaylandConnection& wayland, RenderContext& renderContext, ConfigService& config, ToastCardBuilder& cards,
    const Callbacks& callbacks
)
    : m_wayland(wayland), m_renderContext(renderContext), m_config(config), m_builder(cards), m_callbacks(callbacks) {}

ToastSurface::~ToastSurface() {
  // A tooltip popup must go before its parent layer surface.
  TooltipManager::instance().forceDestroyForParent(m_surface->layerSurface());
}

bool ToastSurface::initialize(const WaylandOutput& output, LayerSurfaceConfig config) {
  m_output = output.output;
  m_surface = std::make_unique<LayerSurface>(m_wayland, std::move(config));
  m_surface->setRenderContext(&m_renderContext);
  m_surface->setConfigureCallback([this](std::uint32_t /*w*/, std::uint32_t /*h*/) { m_surface->requestLayout(); });
  m_surface->setPrepareFrameCallback([this](bool /*needsUpdate*/, bool needsLayout) { prepareFrame(needsLayout); });
  m_surface->setFrameTickCallback([this](float /*deltaMs*/) {
    // The final slide tick already reports inactive, but still needs the new input region.
    updateInputRegion();
  });
  m_surface->setAnimationManager(&m_animations);

  if (!m_surface->initialize(output.output)) {
    kLog.warn("notification toast: failed to initialize surface on {}", output.connectorName);
    return false;
  }
  kLog.debug("notification toast: surface created on {}", output.connectorName);
  return true;
}

void ToastSurface::shutDown() {
  m_animations.cancelAll();
  m_input.setSceneRoot(nullptr);
}

void ToastSurface::requestRebuild() {
  m_rebuildRequested = true;
  m_surface->requestLayout();
}

ToastStyle ToastSurface::style() const { return ToastStyle(m_config.config()); }

// --- Cards ---

ToastSurface::CardState* ToastSurface::find(std::uint32_t id) {
  const auto it = std::ranges::find(m_cards, id, &CardState::id);
  return it != m_cards.end() ? &*it : nullptr;
}

const ToastCard* ToastSurface::findCard(std::uint32_t id) const {
  const auto it = std::ranges::find(m_cards, id, &CardState::id);
  return it != m_cards.end() ? &it->card : nullptr;
}

void ToastSurface::buildCard(CardState& state, const ToastContent& content) {
  m_renderContext.makeCurrent(m_surface->renderTarget());
  m_sceneRoot->addChild(
      m_builder.build(state.card, m_surface->renderTarget().renderer(), content, m_surface->wlSurface(), [this] {
        m_surface->requestRedraw();
      })
  );
}

void ToastSurface::addCard(const ToastContent& content) {
  auto& state = m_cards.emplace_back(CardState{.id = content.notificationId});
  buildCard(state, content);

  InputArea* const root = state.card.root;
  root->setOnEnter([this, root, id = content.notificationId, durationMs = content.displayDurationMs,
                    hasDefaultAction = content.hasAction("default")](const InputArea::PointerData&) {
    root->setCursorShape(
        hasDefaultAction ? WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER : WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT
    );
    m_builder.callbacks().hoverChanged(id, durationMs, true);
  });
  root->setOnLeave([this, root, id = content.notificationId, durationMs = content.displayDurationMs] {
    root->setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
    m_builder.callbacks().hoverChanged(id, durationMs, false);
  });
}

void ToastSurface::rebuildCard(const ToastContent& content) {
  auto* state = find(content.notificationId);
  if (state == nullptr) {
    return;
  }
  // Animations of the old card end with its nodes.
  m_sceneRoot->removeChild(state->card.root);
  *state = {.id = content.notificationId};
  buildCard(*state, content);
}

void ToastSurface::revealCard(std::uint32_t id, float from, float y) {
  auto* state = find(id);
  if (state == nullptr) {
    return;
  }
  const ToastStyle current = style();
  m_animations.cancel(std::exchange(state->entryAnimId, 0));
  state->card.applyReveal(current, from, y);
  if (from >= 1.0F) {
    m_callbacks.cardRevealed(id);
    return;
  }
  // Card removal can shift m_cards during an animation. Look the state up again by
  // notification id in completion callbacks instead of capturing it.
  state->entryAnimId = m_animations.animate(
      from, 1.0F, Style::animNormal, Easing::EaseOutCubic,
      [card = state->card, current, y](float v) { card.applyReveal(current, v, y); },
      [this, id] {
        if (auto* finished = find(id); finished != nullptr) {
          finished->entryAnimId = 0;
        }
        m_callbacks.cardRevealed(id);
      },
      state->card.root
  );
}

void ToastSurface::slideCard(std::uint32_t id, float y) {
  auto* state = find(id);
  if (state == nullptr) {
    return;
  }
  m_animations.cancel(std::exchange(state->slideAnimId, 0));
  const ToastStyle current = style();
  if (state->entryAnimId != 0) {
    revealCard(id, state->card.revealed(current), y);
    return;
  }
  state->slideAnimId = m_animations.animate(
      state->card.root->y(), y, Style::animNormal, Easing::EaseInOutQuad,
      [root = state->card.root, x = current.sidePadding](float v) { root->setPosition(x, v); },
      [this, id] {
        if (auto* finished = find(id); finished != nullptr) {
          finished->slideAnimId = 0;
        }
      },
      state->card.root
  );
}

void ToastSurface::flashCard(std::uint32_t id) {
  if (const auto* card = findCard(id); card != nullptr) {
    card->foreground->setOpacity(0.7F);
    m_animations.animate(
        0.7F, 1.0F, Style::animFast, Easing::EaseOutCubic,
        [foreground = card->foreground](float v) { foreground->setOpacity(v); }, {}, card->foreground
    );
  }
}

void ToastSurface::dismissCard(std::uint32_t id, std::function<void()> onDone) {
  auto* state = find(id);
  if (state == nullptr) {
    return;
  }
  for (auto* animation : {&state->countdownAnimId, &state->entryAnimId, &state->slideAnimId, &state->exitAnimId}) {
    m_animations.cancel(std::exchange(*animation, 0));
  }
  const ToastStyle current = style();
  state->exitAnimId = m_animations.animate(
      state->card.revealed(current), 0.0F, Style::animNormal, Easing::EaseInOutQuad,
      [card = state->card, current, y = state->card.root->y()](float v) { card.applyReveal(current, v, y); },
      [this, id, onDone = std::move(onDone)] {
        if (auto* finished = find(id); finished != nullptr) {
          finished->exitAnimId = 0;
        }
        onDone();
      },
      state->card.root
  );
  updateInputRegion();
  m_surface->requestRedraw();
}

void ToastSurface::removeCard(std::uint32_t id) {
  const auto* card = findCard(id);
  if (card == nullptr) {
    return;
  }
  if (isWithin(m_input.focusedArea(), card->root)) {
    m_input.setFocus(nullptr);
  }
  // Its animations end with its nodes.
  m_sceneRoot->removeChild(card->root);
  std::erase_if(m_cards, [id](const CardState& state) { return state.id == id; });
  syncKeyboardInteractivity();
  finishCards();
}

void ToastSurface::finishCards() {
  updateInputRegion();
  if (m_pointerInside) {
    m_input.pointerMotion(m_lastPointerX, m_lastPointerY, 0);
  }
  m_surface->requestRedraw();
}

void ToastSurface::updateInputRegion() {
  std::vector<InputRect> rects;
  rects.reserve(m_cards.size());
  for (const auto& state : m_cards) {
    const Node* root = state.card.root;
    if (root->width() <= 0.5F || root->height() <= 0.5F) {
      continue;
    }
    const int rx = static_cast<int>(std::floor(root->x()));
    const int ry = static_cast<int>(std::floor(root->y()));
    const int rw = std::max(1, static_cast<int>(std::ceil(root->width())));
    const int rh = std::max(1, static_cast<int>(std::ceil(root->height())));
    rects.push_back({rx, ry, rw, rh});
  }
  m_surface->setInputRegion(rects);
}

// --- Countdown ---

void ToastSurface::setProgress(std::uint32_t id, float remaining) {
  if (const auto* card = findCard(id); card != nullptr && card->progressBar != nullptr) {
    card->progressBar->setProgress(remaining);
  }
}

void ToastSurface::startCountdown(std::uint32_t id, float remaining, int durationMs) {
  auto* state = find(id);
  if (state == nullptr) {
    return;
  }
  setProgress(id, remaining);
  ProgressBar* const progressBar = state->card.progressBar;
  const void* owner =
      progressBar != nullptr ? static_cast<const void*>(progressBar) : static_cast<const void*>(state->card.foreground);
  m_animations.cancel(std::exchange(state->countdownAnimId, 0));
  state->countdownAnimId = m_animations.animateTimer(
      remaining, 0.0F, static_cast<float>(durationMs) * remaining, Easing::Linear,
      [this, progressBar, id](float v) {
        if (progressBar != nullptr) {
          progressBar->setProgress(v);
        }
        m_callbacks.countdownTick(id, v);
      },
      [this, id] { m_callbacks.countdownFinished(id); }, owner
  );
  m_surface->requestRedraw();
}

void ToastSurface::stopCountdown(std::uint32_t id) {
  if (auto* state = find(id); state != nullptr) {
    m_animations.cancel(std::exchange(state->countdownAnimId, 0));
  }
}

// --- Frames ---

void ToastSurface::prepareFrame(bool needsLayout) {
  const auto width = m_surface->width();
  const auto height = m_surface->height();
  if (width == 0 || height == 0) {
    return;
  }

  if (!m_renderContext.makeCurrent(m_surface->renderTarget())) {
    return;
  }
  Renderer& renderer = m_surface->renderTarget().renderer();
  const float renderScale = renderer.renderScale();
  if (std::abs(m_sceneRenderScale - renderScale) > 0.0001F) {
    m_sceneRenderScale = renderScale;
    m_rebuildRequested = true;
  }

  const bool needsSceneBuild = m_sceneRoot == nullptr
      || static_cast<std::uint32_t>(std::round(m_sceneRoot->width())) != width
      || static_cast<std::uint32_t>(std::round(m_sceneRoot->height())) != height;
  const bool needsRebuild = needsSceneBuild || m_rebuildRequested;
  m_rebuildRequested = false;

  // Generic scene graph layout dirt can come from paint-only toast interactions,
  // such as reveal clipping or hover state. Rebuilding here would restart active
  // entry/exit/countdown animations; only explicit toast rebuild requests should
  // tear down the card scene.
  if (needsRebuild) {
    UiPhaseScope layoutPhase(UiPhase::Layout);
    buildScene(width, height);
  } else if (needsLayout && m_sceneRoot != nullptr) {
    // Control layout dirt (e.g. inline-reply Input caret/text metrics) must run here;
    // redraw-only leaves placeholder styling and a stuck caret at byte 0.
    UiPhaseScope layoutPhase(UiPhase::Layout);
    m_sceneRoot->layout(renderer);
    m_surface->requestRedraw();
  }
}

void ToastSurface::buildScene(std::uint32_t width, std::uint32_t height) {
  uiAssertNotRendering("ToastSurface::buildScene");
  auto sceneRoot = ui::node({
      .width = static_cast<float>(width),
      .height = static_cast<float>(height),
      .configure = [this](Node& node) { node.setAnimationManager(&m_animations); },
  });

  m_input.setSceneRoot(sceneRoot.get());
  m_input.setTextInputContext(m_surface->wlSurface(), m_wayland.textInputService());
  m_sceneRoot = std::move(sceneRoot);
  m_cards.clear();
  m_input.setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
    m_wayland.setCursorShape(serial, shape);
  });
  m_input.setHoverChangeCallback([this](InputArea* /*old*/, InputArea* next) {
    TooltipManager::instance().onHoverChange(next, m_surface->layerSurface(), m_output);
  });
  m_surface->setSceneRoot(m_sceneRoot.get());

  m_callbacks.cardsLost(*this);
  finishCards();
}

// --- Input ---

void ToastSurface::enterReplyMode(std::uint32_t id) {
  if (auto* state = find(id); state != nullptr) {
    state->replyMode = true;
    if (Node* actionsRow = state->card.actionsRow; actionsRow != nullptr) {
      actionsRow->setVisible(false);
      actionsRow->setParticipatesInLayout(false);
    }
    if (Node* replyRow = state->card.replyRow; replyRow != nullptr) {
      replyRow->setVisible(true);
      replyRow->setParticipatesInLayout(true);
    }
    m_surface->requestLayout();
  }
  syncKeyboardInteractivity();
}

void ToastSurface::syncKeyboardInteractivity() {
  const bool needsKeyboard = std::ranges::any_of(m_cards, &CardState::replyMode);
  m_surface->setKeyboardInteractivity(needsKeyboard ? LayerShellKeyboard::OnDemand : LayerShellKeyboard::None);
}

bool ToastSurface::replyFieldFocused() const {
  const InputArea* focused = m_input.focusedArea();
  return focused != nullptr && std::ranges::any_of(m_cards, [focused](const CardState& state) {
           return state.card.replyInput != nullptr && state.card.replyInput->inputArea() == focused;
         });
}

void ToastSurface::clearReplyFocus() {
  if (replyFieldFocused()) {
    m_input.setFocus(nullptr);
    m_surface->requestRedraw();
  }
}

void ToastSurface::clearReplyFocusOnPress(const PointerEvent& event) {
  if (event.surface == m_surface->wlSurface()) {
    if (m_sceneRoot == nullptr) {
      return;
    }
    const Node* hit = Node::hitTest(m_sceneRoot.get(), static_cast<float>(event.sx), static_cast<float>(event.sy));
    const bool hitsReplyField = std::ranges::any_of(m_cards, [hit](const CardState& state) {
      return state.card.replyInput != nullptr && isWithin(hit, state.card.replyInput);
    });
    if (hitsReplyField) {
      return;
    }
  }
  clearReplyFocus();
}

bool ToastSurface::onPointerEvent(const PointerEvent& event) {
  const auto x = static_cast<float>(event.sx);
  const auto y = static_cast<float>(event.sy);
  const bool onSurface = event.surface == m_surface->wlSurface();
  bool consumed = false;

  switch (event.type) {
  case PointerEvent::Type::Enter:
    if (onSurface) {
      m_pointerInside = true;
      m_lastPointerX = x;
      m_lastPointerY = y;
      m_input.pointerEnter(x, y, event.serial);
    }
    break;
  case PointerEvent::Type::Leave:
    if (onSurface) {
      m_pointerInside = false;
      m_callbacks.pointerLeft(*this);
      clearReplyFocus();
      m_input.pointerLeave();
    }
    break;
  case PointerEvent::Type::Motion:
    if (m_pointerInside) {
      m_lastPointerX = x;
      m_lastPointerY = y;
      m_input.pointerMotion(x, y, 0);
    }
    break;
  case PointerEvent::Type::Button:
    if (m_pointerInside) {
      m_lastPointerX = x;
      m_lastPointerY = y;
      m_input.pointerMotion(x, y, event.serial);
      m_input.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
      consumed = true;
    }
    break;
  case PointerEvent::Type::Axis:
    break;
  }

  // Hover state changes on child controls (buttons, close icons) can mark the tree
  // layoutDirty, but toast cards do not actually change geometry on hover, and
  // requestLayout() here would tear down the whole scene via buildScene(), killing
  // any in-flight entry/exit/slide/countdown animations. Treat pointer-driven dirt
  // as a redraw.
  if (m_sceneRoot != nullptr && (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty())) {
    m_surface->requestRedraw();
  }
  return consumed;
}

bool ToastSurface::onKeyboardEvent(const KeyboardEvent& event) {
  if (!replyFieldFocused()) {
    return false;
  }
  m_input.keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
  if (m_sceneRoot->paintDirty() || m_sceneRoot->layoutDirty()) {
    m_surface->requestRedraw();
  }
  return true;
}
