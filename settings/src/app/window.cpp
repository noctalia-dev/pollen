#include "app/window.h"

#include "pollen-desktop-ipc/fonts.h"
#include "render/animation/motion_service.h"
#include "render/render_context.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/ui_parts.h"
#include "wayland/toplevel_surface.h"
#include "wayland/wayland_connection.h"

#include <cmath>

namespace pollen {
  namespace {
    // A GUI override can exist without a handwritten value (windowStyle test).
    bool loaded(const Model& model, std::string_view id) {
      const auto* state = model.state.find(id);
      return state->inherited || state->overrideValue;
    }
  } // namespace

  bool styleEnabled(const Model& model, std::string_view id) { return !loaded(model, id) || parts::enabled(model, id); }

  float interfaceScale(const Model& model) {
    constexpr std::string_view id = "accessibility.ui_scale";
    return loaded(model, id) ? static_cast<float>(std::get<int>(model.get(id))) / 100.F : 1.F;
  }

  std::pair<std::uint32_t, std::uint32_t> settingsMinimumSize(float scale) {
    return {static_cast<std::uint32_t>(std::lround(800 * scale)), static_cast<std::uint32_t>(std::lround(580 * scale))};
  }

  void applyWindowStyle(const Model& model, RenderContext& render, std::uint16_t effects) {
    using namespace parts;
    MotionService::instance().setEnabled(styleEnabled(model, "shell.animation.enabled"));
    if (effects & Effect::Theme) {
      constexpr std::string_view radius = "shell.corner_radius_scale";
      Style::setCornerRadiusScale(
          loaded(model, radius) ? static_cast<float>(std::get<int>(model.get(radius))) / 100.F : 1.F
      );
      Style::setButtonBordersEnabled(styleEnabled(model, "shell.button_borders"));
      Style::setInputBordersEnabled(styleEnabled(model, "shell.input_borders"));
      Style::setPopupBordersEnabled(styleEnabled(model, "shell.popup_borders"));
      Style::setCardBordersEnabled(styleEnabled(model, "shell.card_borders"));
      Style::setPopupShadowsEnabled(styleEnabled(model, "shell.popup_shadows"));
    }
    if (effects & Effect::Font) {
      namespace fonts = desktop::ipc::fonts;
      render.setTextFontFamily(
          model.fontFamily(setting(fonts::id(fonts::family))), model.fontFamily(setting(fonts::id(fonts::monospace)))
      );
      const auto size = fonts::id(fonts::size);
      const double points = loaded(model, size) ? std::get<int>(model.get(size)) / 10.0 : fonts::defaultSize;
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
