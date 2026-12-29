#pragma once

#include "audio.h"

#include <limits>
#include <nlohmann/json.hpp>
#include <optional>

namespace pollen::desktop::ipc::audio {
  // NOLINTBEGIN(modernize-use-constraints)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Device, id, name, label, available)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Choice, index, name, label)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Choices, active, options)
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Card, serial, name, label, profiles)
  NLOHMANN_JSON_SERIALIZE_ENUM(
      Speakers, {{Speakers::Other, "other"}, {Speakers::Mono, "mono"}, {Speakers::Stereo, "stereo"}}
  )
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(
      Endpoint, devices, defaultId, serial, speakers, balance, muted, presets, activePreset, ports
  )
  NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Status, output, input, cards, systemSounds)
  // NOLINTEND(modernize-use-constraints)

  inline void to_json(nlohmann::json& j, const Request& request) {
    j = {{"input", request.input}, {"id", request.id}, {"name", request.name}};
    if (const auto* balance = std::get_if<Balance>(&request.change)) {
      j["balance"] = balance->percent;
    } else {
      j["select"] = true;
    }
  }

  inline void to_json(nlohmann::json& j, const HardwareChange& change) {
    j = {
        {"serial", change.serial},
        {"name", change.name},
        {change.selector == Selector::Port ? "port" : "profile", change.index}
    };
  }

  inline void to_json(nlohmann::json& j, const SystemSounds& sounds) { j = {{"system-sounds", sounds.percent}}; }

  inline std::optional<Request> parseRequest(const nlohmann::json& j) {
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
    if (j.size() != 4 + j.count("cmd")) {
      return std::nullopt;
    }
    const auto balance = j.find("balance");
    if (!result.input
        && balance != j.end()
        && balance->is_number_integer()
        && balance->get<double>() >= -100
        && balance->get<double>() <= 100) {
      result.change = Balance{balance->get<int>()};
    } else if (!j.contains("select") || j.at("select") != true) {
      return std::nullopt;
    }
    return result;
  }

  inline std::optional<Action> parseAction(const nlohmann::json& j) {
    if (const auto sounds = j.find("system-sounds"); sounds != j.end()) {
      if (j.size() != 1 + j.count("cmd")
          || !sounds->is_number_integer()
          || sounds->get<double>() < 0
          || sounds->get<double>() > 100) {
        return std::nullopt;
      }
      return SystemSounds{sounds->get<int>()};
    }
    if (!j.contains("port") && !j.contains("profile") && !j.contains("serial")) {
      return parseRequest(j);
    }
    const auto serial = j.find("serial");
    const auto name = j.find("name");
    const bool port = j.contains("port");
    const auto index = j.find(port ? "port" : "profile");
    if (j.size() != 3 + j.count("cmd")
        || serial == j.end()
        || !serial->is_number_unsigned()
        || *serial == 0
        || name == j.end()
        || !name->is_string()
        || name->get_ref<const std::string&>().empty()
        || index == j.end()
        || !index->is_number_unsigned()
        || index->get<std::uint64_t>() > std::numeric_limits<std::int32_t>::max()) {
      return std::nullopt;
    }
    return HardwareChange{
        port ? Selector::Port : Selector::Profile, serial->get<std::uint64_t>(), index->get<std::int32_t>(),
        name->get<std::string>()
    };
  }

} // namespace pollen::desktop::ipc::audio
