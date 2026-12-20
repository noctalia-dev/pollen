#pragma once

#include "screenshot/annotate/tools.h"

#include <cstddef>
#include <cstdint>
#include <optional>

namespace screenshot::annotate {

  enum class AnnotationKeyAction : std::uint8_t {
    SelectTool,
    CycleFill,
    Freeze,
    ToggleCursor,
    // Pick swatch `swatch`, like clicking it; tools that ignore color leave the key unhandled.
    Color,
    Thinner,
    Thicker,
    ResetView,
    ZoomOut,
    ZoomIn,
    CaptureRegion,
    CaptureWindow,
    Undo,
    Redo,
    Copy,
    Save,
    // Image mode only; elsewhere the key stays unhandled.
    Done,
  };

  struct AnnotationKeyCommand {
    AnnotationKeyAction action = AnnotationKeyAction::SelectTool;
    AnnotationTool tool = AnnotationTool::Brush;
    std::size_t swatch = 0;

    bool operator==(const AnnotationKeyCommand&) const = default;
  };

  // The editor shortcut for a pressed key, once text editing and Escape have had their turn.
  [[nodiscard]] std::optional<AnnotationKeyCommand> annotationKeyCommand(std::uint32_t sym, std::uint32_t modifiers);

} // namespace screenshot::annotate
