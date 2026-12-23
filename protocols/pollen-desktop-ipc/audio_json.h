#pragma once

#include "audio.h"

#include <limits>
#include <nlohmann/json.hpp>
#include <optional>

namespace pollen::desktop::ipc::audio {
  // NOLINTBEGIN(modernize-use-constraints)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Device, id, name, label, available)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Endpoint, devices, defaultId, volume, muted, presets, activePreset)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Status, output, input, maxVolume)
  // NOLINTEND(modernize-use-constraints)

  inline void to_json(nlohmann::json& j, const Request& request) {
    j = {{"input", request.input}, {"id", request.id}, {"name", request.name}};
    if (const auto* volume = std::get_if<Volume>(&request.change)) {
      j["volume"] = volume->percent;
    } else if (const auto* mute = std::get_if<Mute>(&request.change)) {
      j["mute"] = mute->muted;
    } else {
      j["select"] = true;
    }
  }

  inline std::optional<Request> parseRequest(const nlohmann::json& j, int maxVolume) {
    const auto mic = j.find("input");
    const auto id = j.find("id");
    const auto name = j.find("name");
    if (mic == j.end()
        || !mic->is_boolean()
        || id == j.end()
        || !id->is_number_unsigned()
        || *id == 0
        || id->get<std::uint64_t>() > std::numeric_limits<std::uint32_t>::max()
        || name == j.end()
        || !name->is_string()) {
      return std::nullopt;
    }
    Request result{mic->get<bool>(), id->get<std::uint32_t>(), name->get<std::string>(), Select{}};
    const auto volume = j.find("volume");
    const auto mute = j.find("mute");
    if (j.contains("select")) {
      if (j.at("select") != true || volume != j.end() || mute != j.end()) {
        return std::nullopt;
      }
    } else if (
        volume != j.end()
        && mute == j.end()
        && volume->is_number_unsigned()
        && volume->get<std::uint64_t>() <= static_cast<std::uint64_t>(maxVolume)
    ) {
      result.change = Volume{volume->get<int>()};
    } else if (mute != j.end() && volume == j.end() && mute->is_boolean()) {
      result.change = Mute{mute->get<bool>()};
    } else {
      return std::nullopt;
    }
    return result;
  }

} // namespace pollen::desktop::ipc::audio
