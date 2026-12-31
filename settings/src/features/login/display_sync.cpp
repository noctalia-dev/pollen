#include "features/login/display_sync.h"

#include "features/cursors/themes.h"
#include "ipc/lock.h"
#include "pollen-desktop-ipc/login.h"
#include "umbriel-ipc/client.h"

#include <algorithm>
#include <array>
#include <nlohmann/json.hpp>
#include <string_view>

namespace pollen::login {
  bool syncLockOutput(GCancellable* cancel) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    const auto output = umbriel::ipc::configGet(umbriel::ipc::socketPath(), lock::outputSetting, deadline);
    if (!output || !output->is_string() || g_cancellable_is_cancelled(cancel)) {
      return false;
    }
    g_autoptr(GVariant) value = g_variant_ref_sink(g_variant_new_string(output->get_ref<const std::string&>().c_str()));
    return request(updateLockOutput, nullptr, cancel, value) == State::Mine;
  }

  bool syncPointer(GCancellable* cancel) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    const auto cursor = umbriel::ipc::configGet(umbriel::ipc::socketPath(), "input.cursor", deadline);
    if (!cursor || !cursor->is_object() || g_cancellable_is_cancelled(cancel)) {
      return false;
    }
    try {
      g_autoptr(GVariant) images = cursors::loginFrames(cursor->value("theme", ""), cursor->value("size", 24));
      return request(updatePointer, nullptr, cancel, images) == State::Mine;
    } catch (const nlohmann::json::exception&) {
      return false;
    }
  }

  bool syncDisplays(const nlohmann::json& outputs, GCancellable* cancel) {
    if (!outputs.is_array() || outputs.empty()) {
      return false;
    }
    static constexpr std::array<std::string_view, 8> transforms{"normal",  "90",         "180",         "270",
                                                                "flipped", "flipped-90", "flipped-180", "flipped-270"};
    g_autoptr(GVariantBuilder) rows = g_variant_builder_new(G_VARIANT_TYPE(displaySignature));
    try {
      for (const auto& output : outputs) {
        const auto& position = output.at("position");
        const auto& modes = output.at("modes");
        const auto current =
            std::ranges::find_if(modes, [](const nlohmann::json& mode) { return mode.at("current").get<bool>(); });
        const bool enabled = output.at("enabled").get<bool>();
        const auto* const transform = std::ranges::find(transforms, output.at("transform").get<std::string>());
        if ((enabled && current == modes.end()) || transform == transforms.end()) {
          return false;
        }
        const auto& identity = output.at("config_name");
        g_variant_builder_add(
            rows, "(ssbiiiiidi)", output.at("name").get_ref<const std::string&>().c_str(),
            identity.is_null() ? "" : identity.get_ref<const std::string&>().c_str(), enabled,
            position.at("x").get<int>(), position.at("y").get<int>(), enabled ? current->at("width").get<int>() : 0,
            enabled ? current->at("height").get<int>() : 0, enabled ? current->at("refresh_mhz").get<int>() : 0,
            output.at("scale").get<double>(), static_cast<int>(transform - transforms.begin())
        );
      }
    } catch (const nlohmann::json::exception&) {
      return false;
    }
    g_autoptr(GVariant) displays = g_variant_ref_sink(g_variant_builder_end(rows));
    return request(updateDisplays, nullptr, cancel, displays) == State::Mine;
  }
} // namespace pollen::login
