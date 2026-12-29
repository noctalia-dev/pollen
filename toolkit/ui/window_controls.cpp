#include "ui/window_controls.h"

#include "ui/builders.h"
#include "wayland/toplevel_surface.h"

#include <functional>
#include <memory>
#include <numbers>
#include <utility>

namespace ui {
  namespace {
    // All three marks share the same bounds, including the bottom edge of the minimize line.
    constexpr float kSize = 12.F;
    constexpr float kStroke = 1.25F;

    std::unique_ptr<Button> control(std::string tooltip, std::function<void()> action, std::unique_ptr<Node> mark) {
      auto result = button(
          {.controlHeight = Style::controlHeightSm,
           .variant = ButtonVariant::Ghost,
           .tooltip = std::move(tooltip),
           .padding = 0.F,
           .width = Style::controlHeightSm,
           .onClick = std::move(action)}
      );
      mark->setHitTestVisible(false);
      result->addChild(std::move(mark));
      return result;
    }

    std::unique_ptr<Box> line(float width) {
      return box(
          {.fill = colorSpecFromRole(ColorRole::OnSurface), .radius = kStroke / 2, .width = width, .height = kStroke}
      );
    }

    std::unique_ptr<Node> cross() {
      auto mark = node({.width = kSize, .height = kSize});
      constexpr float length = (kSize - kStroke) * std::numbers::sqrt2_v<float> + kStroke;
      constexpr float angle = std::numbers::pi_v<float> / 4;
      for (float rotation : {-angle, angle}) {
        auto stroke = line(length);
        stroke->setPosition((kSize - length) / 2, (kSize - kStroke) / 2);
        stroke->setRotation(rotation);
        mark->addChild(std::move(stroke));
      }
      return mark;
    }
  } // namespace

  void WindowControls::appendTo(Flex& row, ToplevelSurface& surface, WindowControlLabels labels) {
    auto dash = line(kSize);
    dash->setPosition(0, kSize - kStroke);
    auto minimize = control(
        std::move(labels.minimize), [&surface] { surface.minimize(); },
        node({.width = kSize, .height = kSize}, std::move(dash))
    );
    auto square = box(
        {.fill = clearColorSpec(),
         .border = colorSpecFromRole(ColorRole::OnSurface),
         .borderWidth = kStroke,
         .styleRadius = 2.F,
         .width = kSize,
         .height = kSize}
    );
    auto maximize = control(std::move(labels.maximize), [&surface] { surface.toggleMaximized(); }, std::move(square));
    auto close = control(std::move(labels.close), [&surface] { surface.close(); }, cross());
    m_minimize = minimize.get();
    m_maximize = maximize.get();
    m_close = close.get();
    row.addChild(std::move(minimize));
    row.addChild(std::move(maximize));
    row.addChild(std::move(close));
    sync(surface);
  }

  void WindowControls::sync(const ToplevelSurface& surface) const {
    const bool visible = surface.showsWindowControls();
    m_minimize->setVisible(visible && surface.canMinimize());
    m_maximize->setVisible(visible && surface.canMaximize());
    m_close->setVisible(visible);
  }
} // namespace ui
