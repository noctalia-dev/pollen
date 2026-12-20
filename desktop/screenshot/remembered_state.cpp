#include "screenshot/remembered_state.h"

#include "config/color_spec.h"
#include "config/config_service.h"
#include "core/log.h"

#include <charconv>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>

namespace {

  constexpr Logger kLog("screenshot");
  constexpr const char* kStateOwner = "screenshot";
  constexpr const char* kLastRegionKey = "last_region";
  constexpr const char* kAnnotateStateOwner = "annotate";
  constexpr const char* kBackdropStateKey = "backdrop";

  std::optional<double> parseDouble(std::string_view text) {
    double value = 0.0;
    const auto* end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(value)) {
      return std::nullopt;
    }
    return value;
  }

  std::optional<screenshot::annotate::AnnotationColor> parseAnnotationColor(std::string_view text) {
    std::array<float, 4> channels{};
    std::size_t index = 0;
    std::size_t start = 0;
    while (index < channels.size()) {
      const std::size_t comma = text.find(',', start);
      const std::string_view field = text.substr(start, comma == std::string_view::npos ? comma : comma - start);
      const auto parsed = parseDouble(field);
      if (!parsed.has_value()) {
        return std::nullopt;
      }
      channels[index] = std::clamp(static_cast<float>(*parsed), 0.0F, 1.0F);
      ++index;
      if (comma == std::string_view::npos) {
        break;
      }
      start = comma + 1;
    }
    if (index != channels.size()) {
      return std::nullopt;
    }
    return screenshot::annotate::AnnotationColor{
        .r = channels[0],
        .g = channels[1],
        .b = channels[2],
        .a = channels[3],
    };
  }

  std::string encodeRegion(const screenshot::Region& region) {
    return std::format("{},{},{},{}", region.x, region.y, region.width, region.height);
  }

  std::optional<screenshot::Region> parseRegion(std::string_view text) {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    std::istringstream input{std::string(text)};
    char firstSeparator = 0;
    char secondSeparator = 0;
    char thirdSeparator = 0;
    if (!(input >> x >> firstSeparator >> y >> secondSeparator >> width >> thirdSeparator >> height)
        || firstSeparator != ','
        || secondSeparator != ','
        || thirdSeparator != ',') {
      return std::nullopt;
    }
    if (width < 2 || height < 2) {
      return std::nullopt;
    }
    return screenshot::Region{.x = x, .y = y, .width = width, .height = height};
  }

} // namespace

namespace screenshot {

  annotate::AnnotationToolState loadAnnotationToolState(const ConfigService& config) {
    annotate::AnnotationToolState state = annotate::defaultAnnotationToolState();
    if (const auto tool = config.stateString(kAnnotateStateOwner, "tool"); tool.has_value()) {
      if (const auto parsed = annotate::annotationToolFromName(*tool); parsed.has_value()) {
        state.tool = *parsed;
      }
    }
    if (const auto fill = config.stateString(kAnnotateStateOwner, "fill"); fill.has_value()) {
      if (const auto parsed = annotate::annotationFillModeFromName(*fill); parsed.has_value()) {
        state.fill = *parsed;
      }
    }
    if (const auto encoded = config.stateString(kAnnotateStateOwner, "toolbar_positions"); encoded.has_value()) {
      const nlohmann::json positions = nlohmann::json::parse(*encoded, nullptr, false);
      bool invalid = !positions.is_object();
      if (positions.is_object()) {
        for (const auto& [outputName, position] : positions.items()) {
          if (outputName.empty() || !position.is_object()) {
            invalid = true;
            continue;
          }
          const auto x = position.find("x");
          const auto y = position.find("y");
          if (x == position.end() || y == position.end() || !x->is_number() || !y->is_number()) {
            invalid = true;
            continue;
          }
          const double parsedX = x->get<double>();
          const double parsedY = y->get<double>();
          if (!std::isfinite(parsedX) || !std::isfinite(parsedY)) {
            invalid = true;
            continue;
          }
          state.toolbarPositions.insert_or_assign(outputName, annotate::AnnotationPoint{.x = parsedX, .y = parsedY});
        }
      }
      if (invalid) {
        kLog.warn("invalid annotation toolbar position state");
      }
    }
    for (std::size_t i = 0; i < annotate::kAnnotationToolCount; ++i) {
      const std::string name(annotate::annotationToolName(static_cast<annotate::AnnotationTool>(i)));
      if (const auto width = config.stateString(kAnnotateStateOwner, std::format("width_{}", name));
          width.has_value()) {
        if (const auto parsed = parseDouble(*width); parsed.has_value()) {
          state.width[i] = *parsed;
        }
      }
      if (const auto color = config.stateString(kAnnotateStateOwner, std::format("color_{}", name));
          color.has_value()) {
        if (const auto parsed = parseAnnotationColor(*color); parsed.has_value()) {
          state.color[i] = *parsed;
        }
      }
    }
    return state;
  }

  void persistAnnotationToolState(ConfigService& config, std::string_view key, std::string_view value) {
    config.setStateString(kAnnotateStateOwner, key, value);
  }

  void persistBackdropSettings(ConfigService& config, const BackdropSettings& backdrop) {
    const nlohmann::json json = {
        {"enabled", backdrop.enabled},
        {"gradient", backdrop.gradient},
        {"gradient_start", colorSpecToConfigString(backdrop.gradientStart)},
        {"gradient_end", colorSpecToConfigString(backdrop.gradientEnd)},
        {"gradient_angle", backdrop.gradientAngle},
        {"padding", backdrop.padding},
        {"corner_radius", backdrop.cornerRadius},
        {"shadow", backdrop.shadow},
        {"shadow_color", colorSpecToConfigString(backdrop.shadowColor)},
        {"shadow_opacity", backdrop.shadowOpacity},
        {"shadow_blur", backdrop.shadowBlur},
        {"shadow_offset_x", backdrop.shadowOffsetX},
        {"shadow_offset_y", backdrop.shadowOffsetY},
    };
    persistAnnotationToolState(config, kBackdropStateKey, json.dump());
  }

  BackdropSettings loadBackdropSettings(const ConfigService& config) {
    BackdropSettings backdrop;
    const auto text = config.stateString(kAnnotateStateOwner, kBackdropStateKey);
    if (!text.has_value()) {
      return backdrop;
    }
    const nlohmann::json json = nlohmann::json::parse(*text, nullptr, false);
    if (!json.is_object()) {
      return backdrop;
    }
    const auto read = [&json](const char* key, auto& out) {
      if (const auto it = json.find(key); it != json.end()) {
        try {
          out = it->get<std::remove_reference_t<decltype(out)>>();
        } catch (const nlohmann::json::exception&) {
        }
      }
    };
    const auto readColor = [&json](const char* key, ColorSpec& out) {
      if (const auto it = json.find(key); it != json.end() && it->is_string()) {
        try {
          out = colorSpecFromConfigString(it->get<std::string>());
        } catch (const std::exception&) {
        }
      }
    };
    read("enabled", backdrop.enabled);
    read("gradient", backdrop.gradient);
    readColor("gradient_start", backdrop.gradientStart);
    readColor("gradient_end", backdrop.gradientEnd);
    read("gradient_angle", backdrop.gradientAngle);
    read("padding", backdrop.padding);
    read("corner_radius", backdrop.cornerRadius);
    read("shadow", backdrop.shadow);
    readColor("shadow_color", backdrop.shadowColor);
    read("shadow_opacity", backdrop.shadowOpacity);
    read("shadow_blur", backdrop.shadowBlur);
    read("shadow_offset_x", backdrop.shadowOffsetX);
    read("shadow_offset_y", backdrop.shadowOffsetY);
    return backdrop;
  }

  void rememberRegion(ConfigService& config, const Region& region) {
    if (region.width < 2 || region.height < 2) {
      return;
    }
    config.setStateString(kStateOwner, kLastRegionKey, encodeRegion(region));
  }

  std::optional<Region> loadRememberedRegion(const ConfigService& config) {
    const auto text = config.stateString(kStateOwner, kLastRegionKey);
    if (!text.has_value()) {
      return std::nullopt;
    }
    return parseRegion(*text);
  }

} // namespace screenshot
