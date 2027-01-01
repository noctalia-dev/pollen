#pragma once

#include <cstdint>
#include <functional>
#include <nlohmann/json_fwd.hpp>
#include <string_view>
#include <utility>

class InputDispatcher;
class Node;
class RenderContext;
class SelectDropdownPopup;
class ToplevelSurface;
struct PointerEvent;

namespace pollen {
  class Model;
  using ThemeCallback = std::function<void(bool light, const nlohmann::json& desktopPalette)>;
  // A window style toggle. On, like its default, until Pollen Desktop reports the value.
  bool styleEnabled(const Model& model, std::string_view id);
  float interfaceScale(const Model& model);
  std::pair<std::uint32_t, std::uint32_t> settingsMinimumSize(float scale);
  void applyWindowStyle(const Model& model, RenderContext& render, std::uint16_t effects);
  // Add after decorative content and before controls so the controls receive presses first.
  void addWindowDragArea(Node& parent, ToplevelSurface& surface, float height);
  bool dropdownPointer(SelectDropdownPopup& dropdown, const PointerEvent& event);
  void dispatchPointer(InputDispatcher& dispatcher, const PointerEvent& event);
} // namespace pollen
