#include "shell/bar/widgets/dock/previews.h"

#include "config/config_service.h"
#include "core/deferred_call.h"
#include "core/ui_phase.h"
#include "render/core/texture_manager.h"
#include "render/render_context.h"
#include "render/render_target.h"
#include "render/scene/input_dispatcher.h"
#include "shell/bar/widget.h"
#include "shell/bar/widgets/dock/actions.h"
#include "shell/bar/widgets/dock/art.h"
#include "shell/bar/widgets/dock/geometry.h"
#include "shell/bar/widgets/dock/model.h"
#include "shell/tooltip/tooltip_placement.h"
#include "shell/wayland/layer_shell.h"
#include "shell/wayland/layer_surface.h"
#include "shell/wayland/window_capture.h"
#include "ui/action_overlay.h"
#include "ui/builders.h"
#include "ui/controls/image.h"
#include "ui/controls/scroll_view.h"
#include "ui/popup_chrome.h"
#include "ui/style.h"
#include "wayland/popup_surface.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"
#include "xdg-shell-client-protocol.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace shell::dock {
  namespace {
    using namespace std::chrono_literals;
    constexpr float kGap = Style::spaceSm;
    constexpr float kButton = 28.F;
    constexpr float kHeader = PreviewGrid::headerHeight;
    constexpr float kIcon = 16.F;
    constexpr float kTitleStart = 2 * kGap + kIcon;
  } // namespace

  struct Previews::Popup {
    struct Card {
      float y = 0;
      Label* title = nullptr;
      Image* image = nullptr;
      Glyph* fallback = nullptr;
      std::optional<RgbaImage> pending;
      std::unique_ptr<WindowCapture> capture;
    };

    Previews& owner;
    std::size_t tile;
    PopupSurface surface;
    std::unique_ptr<Node> root;
    InputDispatcher input;
    std::vector<Card> cards;
    PreviewGrid grid{};
    ScrollView* scroll = nullptr;
    std::optional<std::string> focused;
    std::shared_ptr<int> lifetime = std::make_shared<int>(0);

    Popup(Previews& previews, std::size_t index) : owner(previews), tile(index), surface(previews.m_wayland) {}
    const auto& members() const { return owner.m_model.tiles[tile].members; }
    const auto& window(std::size_t ordinal) const { return owner.m_model.windows[members()[ordinal]]; }

    bool open(InputArea& area, const LayerSurface& parent, const WaylandOutput& output) {
      auto cfg = tooltip::anchorConfig(&area);
      const bool vertical = cfg.anchor == XDG_POSITIONER_ANCHOR_LEFT || cfg.anchor == XDG_POSITIONER_ANCHOR_RIGHT;
      const float width = static_cast<float>(output.effectiveLogicalWidth())
          - (vertical ? static_cast<float>(parent.width()) : 0.F)
          - 2 * Style::spaceSm;
      const float height = static_cast<float>(output.effectiveLogicalHeight())
          - (vertical ? 0.F : static_cast<float>(parent.height()))
          - 2 * Style::spaceSm;
      float aspect = 0;
      for (auto index : members()) {
        const auto& win = owner.m_model.windows[index];
        if (win.height > 0) {
          aspect = std::max(aspect, static_cast<float>(win.width) / static_cast<float>(win.height));
        }
      }
      grid = previewGrid(members().size(), width, height, aspect, owner.m_options.previewSize);
      if (!grid.columns) {
        return false;
      }
      cfg.width = popup_chrome::extent(grid.width);
      cfg.height = popup_chrome::extent(grid.height);
      cfg.constraintAdjustment =
          XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y;
      cfg.grab = false;

      input.setCursorShapeCallback([this](auto serial, auto shape) { owner.m_wayland.setCursorShape(serial, shape); });
      surface.setRenderContext(parent.renderContext());
      surface.setConfigureCallback([this](auto, auto) { surface.requestLayout(); });
      surface.setPrepareFrameCallback([this](bool, bool) { prepare(); });
      surface.setDismissedCallback([this] { deferDismiss(); });
      return surface.initialize(LayerShell::popupAttach(parent.layerSurface()), owner.m_host, cfg);
    }

    void deferDismiss() {
      DeferredCall::callLater([this, weak = std::weak_ptr(lifetime)] {
        if (!weak.expired()) {
          owner.dismiss();
        }
      });
    }

    auto activate(std::size_t ordinal, Actions::WindowAction action) {
      return [this, ordinal, action] {
        DeferredCall::callLater([this, weak = std::weak_ptr(lifetime), ordinal, action] {
          if (weak.expired()) {
            return;
          }
          owner.m_actions.actOnMember(tile, ordinal, action);
          if (!weak.expired()) {
            owner.dismiss();
          }
        });
      };
    }

    void build(Renderer& renderer, float width, float height) {
      const auto offset = scroll ? scroll->scrollOffset() : 0.F;
      input.setSceneRoot(nullptr);
      surface.setSceneRoot(nullptr);
      cards.clear();
      root = ui::node({.width = width, .height = height});
      popup_chrome::setShadow(surface, Style::scaledRadiusLg(1.F));
      popup_chrome::addCardBackground(*root, 1.F);
      auto view = ui::scrollView(
          {.out = &scroll,
           .scrollbarVisible = true,
           .viewportPaddingV = 0.F,
           .radius = 0.F,
           .width = width - 2 * kGap,
           .height = height - 2 * kGap,
           .onScrollChanged = [this](float) { surface.requestUpdateOnly(); }}
      );
      view->setPosition(kGap, kGap);
      view->clearFill();
      view->clearBorder();
      view->setScrollbarInside(true);
      auto content = ui::node({.width = width - 2 * kGap, .height = grid.contentHeight});
      focused = owner.m_model.focused;
      Art art;
      cards.resize(members().size());
      for (std::size_t i = 0; i < cards.size(); ++i) {
        auto& card = cards[i];
        const auto column = i % grid.columns;
        const auto rowCount = std::min(grid.columns, cards.size() - (i - column));
        const auto inset = static_cast<float>(grid.columns - rowCount) * .5F;
        const float x = std::round((inset + static_cast<float>(column)) * (grid.cardWidth + kGap));
        card.y = static_cast<float>(i / grid.columns) * (grid.cardHeight + kGap);
        auto box = ui::box({.styleRadius = Style::radiusMd, .width = grid.cardWidth, .height = grid.cardHeight});
        box->setPosition(x, card.y);
        auto* icon = art.add(
            *box, renderer, owner.m_model.tiles[tile], owner.m_model, owner.m_options, owner.m_config.config(), kIcon,
            false, colorSpecFromRole(ColorRole::OnSurface), -1.F
        );
        icon->setPosition(kGap, (kHeader - kIcon) * .5F);
        box->addChild(
            ui::label(
                {.out = &card.title,
                 .font = {.size = Style::fontSizeCaption, .weight = FontWeight::Medium},
                 .maxWidth = grid.cardWidth - kTitleStart - kButton - kGap,
                 .maxLines = 1,
                 .ellipsize = TextEllipsize::End}
            )
        );
        auto fallback = ui::glyph(
            {.out = &card.fallback,
             .glyph = "app-window",
             .glyphSize = 32.F,
             .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
        );
        fallback->measure(renderer);
        fallback->setPosition(
            (grid.cardWidth - fallback->width()) * .5F, kHeader + (imageHeight() - fallback->height()) * .5F
        );
        box->addChild(std::move(fallback));
        box->addChild(ui::image({.out = &card.image, .fit = ImageFit::Contain, .styleRadius = Style::radiusMd}));
        addActionOverlay(
            *box, activate(i, Actions::WindowAction::Focus),
            {.chosen = window(i).windowId == focused,
             .style = {.restFill = colorSpecFromRole(ColorRole::SurfaceContainerHigh)},
             .parts = {{card.title}},
             .requestRedraw = [this] { surface.requestRedraw(); }}
        );
        auto close = ui::button(
            {.glyph = "x",
             .glyphSize = 16.F,
             .controlHeight = kButton,
             .variant = ButtonVariant::Ghost,
             .padding = 0.F,
             .width = kButton,
             .height = kButton,
             .onClick = activate(i, Actions::WindowAction::Close)}
        );
        close->layout(renderer);
        close->setPosition(grid.cardWidth - kButton - Style::spaceXs, Style::spaceXs);
        box->addChild(std::move(close));
        content->addChild(std::move(box));
      }
      view->content()->addChild(std::move(content));
      view->layout(renderer);
      view->setScrollOffset(offset);
      root->addChild(std::move(view));
      surface.setSceneRoot(root.get());
      input.setSceneRoot(root.get());
      input.syncPointerHover();
    }

    float imageWidth() const { return grid.cardWidth - 2 * kGap; }
    float imageHeight() const { return grid.cardHeight - kHeader - kGap; }

    void updateCard(Renderer& renderer, std::size_t i) {
      auto& card = cards[i];
      const float top = scroll->scrollOffset();
      if (card.y + grid.cardHeight <= top || card.y >= top + scroll->contentViewportHeight()) {
        if (card.capture) {
          card.capture.reset();
          card.pending.reset();
          card.image->clear(renderer);
          card.fallback->setVisible(true);
        }
        return;
      }
      const auto& win = window(i);
      if (card.title->setText(win.title.empty() ? win.appId : win.title)) {
        card.title->measure(renderer);
        card.title->setPosition(kTitleStart, std::floor((kHeader - card.title->height()) * .5F));
      }
      if (!card.capture) {
        const float scale = renderer.renderScale();
        const auto* output = owner.m_wayland.outputs().find(owner.m_model.windowOutputs[members()[i]]);
        const ImageExtent limit{
            static_cast<int>(std::ceil(imageWidth() * scale)), static_cast<int>(std::ceil(imageHeight() * scale))
        };
        card.capture = std::make_unique<WindowCapture>(
            owner.m_wayland, win.windowId, ImageExtent{win.width, win.height},
            output ? output->configuredScale() : scale, limit, [this, &card](RgbaImage frame) {
              card.pending = std::move(frame);
              surface.requestUpdateOnly();
            }
        );
      }
      if (!card.pending) {
        return;
      }
      const auto& image = *card.pending;
      if (image.rgba.empty()) {
        card.image->clear(renderer);
      } else {
        const auto w = static_cast<float>(image.width);
        const auto h = static_cast<float>(image.height);
        const auto fit = std::min(imageWidth() / w, imageHeight() / h);
        card.image->setSize(w * fit, h * fit);
        card.image->setPosition((grid.cardWidth - w * fit) * .5F, kHeader + (imageHeight() - h * fit) * .5F);
        card.image->setSourceRaw(
            renderer, image.rgba.data(), image.rgba.size(), image.width, image.height, image.width * 4,
            PixmapFormat::RGBA
        );
      }
      card.fallback->setVisible(!card.image->hasImage());
      card.pending.reset();
    }

    void prepare() {
      if (!surface.width() || !surface.height()) {
        return;
      }
      surface.renderContext()->makeCurrent(surface.renderTarget());
      auto& renderer = surface.renderTarget().renderer();
      UiPhaseScope phase(UiPhase::Layout);
      const auto width = static_cast<float>(surface.width());
      const auto height = static_cast<float>(surface.height());
      if (focused != owner.m_model.focused || !root || root->width() != width || root->height() != height) {
        build(renderer, width, height);
      }
      for (std::size_t i = 0; i < cards.size(); ++i) {
        updateCard(renderer, i);
      }
    }
  };

  Previews::Previews(
      WaylandConnection& wayland, wl_output* host, Widget& widget, const DockModel& model, Actions& actions,
      const DockWidgetOptions& options, ConfigService& config
  )
      : m_wayland(wayland), m_host(host), m_widget(widget), m_model(model), m_actions(actions), m_options(options),
        m_config(config) {}
  Previews::~Previews() = default;

  void Previews::enter(std::size_t tile, InputArea& area) {
    m_hide.stop();
    m_hover = tile;
    m_show.stop();
    if (m_popup && m_popup->tile == tile) {
      return;
    }
    m_show.start(m_popup ? 100ms : 450ms, [this, tile, &area] { show(tile, area); });
  }

  void Previews::leave(std::size_t tile) {
    if (m_hover != tile) {
      return;
    }
    m_hover.reset();
    m_show.stop();
    scheduleHide();
  }

  void Previews::scheduleHide() {
    // Bridge the gap between the two Wayland surfaces without taking a pointer grab.
    if (m_popup) {
      m_hide.start(250ms, [this] { dismiss(); });
    }
  }

  void Previews::show(std::size_t tile, InputArea& area) {
    const auto* parent = m_wayland.extension<LayerShell>().layerSurfaceOwnerFor(m_wayland.lastPointerSurface());
    const auto* output = m_wayland.outputs().find(m_host);
    if (!parent || !parent->renderContext() || !parent->layerSurface() || !output || m_actions.open()) {
      dismiss();
      return;
    }
    m_popup = std::make_unique<Popup>(*this, tile);
    m_widget.setAttachedPopup(Widget::PopupKind::Hover);
    const auto weak = std::weak_ptr(m_popup->lifetime);
    if (!m_popup->open(area, *parent, *output) && !weak.expired()) {
      dismiss();
    }
  }

  void Previews::dismiss() {
    m_show.stop();
    m_hide.stop();
    m_hover.reset();
    if (m_popup) {
      m_popup.reset();
      m_widget.setAttachedPopup(std::nullopt);
    }
  }

  void Previews::refresh() {
    if (m_popup) {
      m_popup->surface.requestUpdateOnly();
    }
  }

  bool Previews::onPointerEvent(const PointerEvent& event) {
    if (!m_popup || !event.surface || event.surface != m_popup->surface.wlSurface()) {
      return false;
    }
    auto& input = m_popup->input;
    const auto x = static_cast<float>(event.sx);
    const auto y = static_cast<float>(event.sy);
    switch (event.type) {
    case PointerEvent::Type::Enter:
      m_hide.stop();
      m_show.stop();
      input.pointerEnter(x, y, event.serial);
      break;
    case PointerEvent::Type::Leave:
      input.pointerLeave();
      scheduleHide();
      break;
    case PointerEvent::Type::Motion:
      input.pointerMotion(x, y, 0);
      break;
    case PointerEvent::Type::Button:
      input.pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
      break;
    case PointerEvent::Type::Axis:
      input.pointerAxis(
          x, y, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines,
          event.axisGestureSerial
      );
      input.syncPointerHover();
      break;
    }
    m_popup->surface.requestRedraw();
    return true;
  }
} // namespace shell::dock
