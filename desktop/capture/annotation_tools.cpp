#include "capture/annotation_tools.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <nlohmann/json.hpp>

namespace capture {
  namespace {

    constexpr double kMinToolWidth = 1.0;
    constexpr double kMaxToolWidth = 100.0;
    constexpr double kMinTextWidth = 8.0;
    constexpr double kMaxTextWidth = 200.0;

  } // namespace

  AnnotationToolState defaultAnnotationToolState() {
    AnnotationToolState state;
    for (std::size_t i = 0; i < kAnnotationToolCount; ++i) {
      state.color[i] = kAnnotationSwatches[0].color;
      state.width[i] = annotationToolDefaultWidth(static_cast<AnnotationTool>(i));
    }
    state.color[annotationToolIndex(AnnotationTool::Highlighter)] = kAnnotationSwatches[1].color;
    return state;
  }

  void writeAnnotationToolState(
      const AnnotationToolState& state, const std::function<void(std::string_view key, std::string_view value)>& set
  ) {
    set("tool", annotationToolName(state.tool));
    set("fill", annotationFillModeName(state.fill));
    nlohmann::json toolbarPositions = nlohmann::json::object();
    for (const auto& [outputName, position] : state.toolbarPositions) {
      toolbarPositions[outputName] = {{"x", position.x}, {"y", position.y}};
    }
    set("toolbar_positions", toolbarPositions.dump());
    for (std::size_t i = 0; i < kAnnotationToolCount; ++i) {
      const std::string name(annotationToolName(static_cast<AnnotationTool>(i)));
      set(std::format("width_{}", name), std::format("{}", state.width[i]));
      const AnnotationColor& color = state.color[i];
      set(std::format("color_{}", name), std::format("{},{},{},{}", color.r, color.g, color.b, color.a));
    }
  }

  std::string_view annotationFillModeName(AnnotationFillMode mode) noexcept {
    switch (mode) {
    case AnnotationFillMode::Off:
      return "off";
    case AnnotationFillMode::Semi:
      return "semi";
    case AnnotationFillMode::Opaque:
      return "opaque";
    }
    return "off";
  }

  std::optional<AnnotationFillMode> annotationFillModeFromName(std::string_view name) noexcept {
    if (name == "off") {
      return AnnotationFillMode::Off;
    }
    if (name == "semi") {
      return AnnotationFillMode::Semi;
    }
    if (name == "opaque") {
      return AnnotationFillMode::Opaque;
    }
    return std::nullopt;
  }

  AnnotationFillMode nextAnnotationFillMode(AnnotationFillMode mode, bool forward) noexcept {
    if (forward) {
      switch (mode) {
      case AnnotationFillMode::Off:
        return AnnotationFillMode::Semi;
      case AnnotationFillMode::Semi:
        return AnnotationFillMode::Opaque;
      case AnnotationFillMode::Opaque:
        return AnnotationFillMode::Off;
      }
    } else {
      switch (mode) {
      case AnnotationFillMode::Off:
        return AnnotationFillMode::Opaque;
      case AnnotationFillMode::Semi:
        return AnnotationFillMode::Off;
      case AnnotationFillMode::Opaque:
        return AnnotationFillMode::Semi;
      }
    }
    return AnnotationFillMode::Off;
  }

  bool annotationToolUsesSize(AnnotationTool tool) noexcept {
    return tool != AnnotationTool::Move && tool != AnnotationTool::Crop;
  }

  bool annotationToolUsesColor(AnnotationTool tool) noexcept {
    return annotationToolUsesSize(tool) && tool != AnnotationTool::Eraser && tool != AnnotationTool::Blur;
  }

  bool annotationToolAvailable(AnnotationTool tool, AnnotationMode mode) noexcept {
    return mode != AnnotationMode::Live || (tool != AnnotationTool::Blur && tool != AnnotationTool::Crop);
  }

  double clampAnnotationToolWidth(AnnotationTool tool, double width) noexcept {
    const bool text = tool == AnnotationTool::Text;
    return std::clamp(width, text ? kMinTextWidth : kMinToolWidth, text ? kMaxTextWidth : kMaxToolWidth);
  }

  std::size_t nearestAnnotationSizePreset(const AnnotationToolState& state, AnnotationTool tool) noexcept {
    const double base = annotationToolDefaultWidth(tool);
    const double width = state.width[annotationToolIndex(tool)];
    std::size_t best = kDefaultAnnotationSizePreset;
    double bestDistance = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < kAnnotationSizePresets.size(); ++i) {
      const double distance = std::abs(width - (base * kAnnotationSizePresets[i]));
      if (distance < bestDistance) {
        bestDistance = distance;
        best = i;
      }
    }
    return best;
  }

} // namespace capture
