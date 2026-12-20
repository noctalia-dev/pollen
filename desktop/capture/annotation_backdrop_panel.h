#pragma once

#include "capture/screenshot_backdrop.h"

#include <array>
#include <cstddef>
#include <functional>
#include <memory>

class Box;
class Flex;
class Input;
class InputDispatcher;
class Renderer;

namespace capture {

  // Image-mode panel that edits the screenshot backdrop: on/off, gradient presets and angle,
  // padding, radius and the shadow.
  class AnnotationBackdropPanel {
  public:
    using Edit = std::function<void(ScreenshotBackdropSettings&)>;
    using EditCallback = std::function<void(const Edit& edit)>;

    static constexpr std::size_t kGradientPresetCount = 9;
    static constexpr std::size_t kSliderCount = 7;

    [[nodiscard]] std::unique_ptr<Flex> build(const ScreenshotBackdropSettings& settings, EditCallback edit);
    void refresh(const ScreenshotBackdropSettings& settings, bool open, Renderer* renderer);
    // Hangs off the toolbar's trailing edge, on whichever side of it has more room.
    void position(const Flex& toolbar, float surfaceWidth, float surfaceHeight);
    // A focused value box takes the keyboard until it hands focus back.
    [[nodiscard]] bool inputFocused(const InputDispatcher& dispatcher) const;

  private:
    Flex* m_panel = nullptr;
    Flex* m_body = nullptr;
    Flex* m_gradientRows = nullptr;
    Flex* m_shadowRows = nullptr;
    std::array<Box*, kGradientPresetCount> m_gradientChips{};
    std::array<Input*, kSliderCount> m_valueInputs{};
    // -2 = chips not yet painted, -1 = no preset matches the current colors.
    int m_markedGradient = -2;
  };

} // namespace capture
