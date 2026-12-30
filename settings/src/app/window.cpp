#include "app/window.h"

#include "pollen-desktop-ipc/fonts.h"
#include "render/animation/motion_service.h"
#include "render/render_context.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/ui_parts.h"
#include "wayland/toplevel_surface.h"
#include "wayland/wayland_connection.h"

namespace pollen {
  void applyWindowStyle(const Model& model, RenderContext& render, std::uint16_t effects) {
    using namespace parts;
    MotionService::instance().setEnabled(enabled(model, "shell.animation.enabled"));
    if (effects & Effect::Theme) {
      Style::setCornerRadiusScale(static_cast<float>(std::get<int>(model.get("shell.corner_radius_scale"))) / 100.F);
      const auto flag = [&model](const char* id) { return std::get<bool>(model.get(id)); };
      Style::setButtonBordersEnabled(flag("shell.button_borders"));
      Style::setInputBordersEnabled(flag("shell.input_borders"));
      Style::setPopupBordersEnabled(flag("shell.popup_borders"));
      Style::setCardBordersEnabled(flag("shell.card_borders"));
      Style::setPopupShadowsEnabled(flag("shell.popup_shadows"));
    }
    if (effects & Effect::Font) {
      namespace fonts = desktop::ipc::fonts;
      render.setTextFontFamily(
          model.fontFamily(setting(fonts::id(fonts::family))), model.fontFamily(setting(fonts::id(fonts::monospace)))
      );
      const double points = std::get<int>(model.get(fonts::id(fonts::size))) / 10.0;
      render.setTextScale(static_cast<float>(text::pixelsFromPoints(points)) / Style::fontSizeBody);
    }
  }

  void addWindowDragArea(Node& parent, ToplevelSurface& surface, float height) {
    parent.addChild(
        ui::inputArea({
            .width = parent.width(),
            .height = height,
            .onPress = [&surface](const InputArea::PointerData& press) {
              if (press.pressed) {
                surface.beginMove(press.serial);
              }
            },
        })
    );
  }

  bool dropdownPointer(SelectDropdownPopup& dropdown, const PointerEvent& e) {
    if (dropdown.isSelectDropdownOpen()) {
      if (dropdown.onPointerEvent(e)) {
        return true;
      }
      if (e.type == PointerEvent::Type::Button && e.pressed) {
        dropdown.closeSelectDropdown();
        return true;
      }
    }
    return false;
  }

  void dispatchPointer(InputDispatcher& dispatcher, const PointerEvent& e) {
    const auto x = static_cast<float>(e.sx), y = static_cast<float>(e.sy);
    switch (e.type) {
    case PointerEvent::Type::Enter:
      dispatcher.pointerEnter(x, y, e.serial);
      break;
    case PointerEvent::Type::Leave:
      dispatcher.pointerLeave();
      break;
    case PointerEvent::Type::Motion:
      dispatcher.pointerMotion(x, y, e.serial);
      break;
    case PointerEvent::Type::Button:
      dispatcher.pointerButton(x, y, e.button, e.pressed, e.serial, e.time, e.touch);
      break;
    case PointerEvent::Type::Axis:
      dispatcher.pointerAxis(
          x, y, e.axis, e.axisSource, e.axisValue, e.axisDiscrete, e.axisValue120, e.axisLines, e.axisGestureSerial
      );
      break;
    }
  }
} // namespace pollen
