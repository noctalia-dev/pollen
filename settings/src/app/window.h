#pragma once

#include <cstdint>
#include <functional>
#include <nlohmann/json_fwd.hpp>

class InputDispatcher;
class RenderContext;
class SelectDropdownPopup;
struct PointerEvent;

namespace pollen {
  class Model;
  using ThemeCallback = std::function<void(bool light, const nlohmann::json& desktopPalette)>;
  void applyWindowStyle(const Model& model, RenderContext& render, std::uint16_t effects);
  bool dropdownPointer(SelectDropdownPopup& dropdown, const PointerEvent& event);
  void dispatchPointer(InputDispatcher& dispatcher, const PointerEvent& event);
} // namespace pollen
