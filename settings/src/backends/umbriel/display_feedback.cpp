#include "backends/umbriel/display_feedback.h"

#include "backends/config_document.h"
#include "umbriel-ipc/client.h"

#include <algorithm>
#include <chrono>

namespace pollen::umbriel {
  namespace {
    using nlohmann::json;
    constexpr auto kFeedbackTimeout = std::chrono::milliseconds(150);

    const json* findOutput(const ipc::Reply& reply, const std::string& name) {
      if (reply) {
        const auto& outputs = lookup(*reply, "outputs");
        if (outputs.is_array()) {
          for (const auto& output : outputs) {
            if (lookup(output, "name") == name) {
              return &output;
            }
          }
        }
      }
      return nullptr;
    }

    std::string_view hdrMessage(const json& reason) {
      if (reason == "display does not advertise PQ" || reason == "display does not advertise BT.2020 primaries") {
        return "settings.displays.hdr-display";
      }
      if (reason == "renderer lacks FP16 output transform") {
        return "settings.displays.hdr-renderer";
      }
      return "settings.displays.hdr-fallback";
    }

    DisplayFeedback collect(std::string_view socket, const json& outputs, ipc::Deadline until) {
      // These reports are optional. A failed query must never block saving or reverting a layout.
      const auto color = ipc::color(socket, until);
      const auto tearing = ipc::tearing(socket, until);
      DisplayFeedback feedback;
      for (const auto& output : outputs) {
        const auto* name = lookup(output, "name").get_ptr<const std::string*>();
        if (!name || name->empty() || lookup(output, "enabled") != true || lookup(output, "powered") == false) {
          continue;
        }
        const auto add = [&](std::string_view field, std::string_view message) {
          feedback.push_back({*name, field, message});
        };
        // A null value means the backend cannot report adaptive sync. False can just mean no fullscreen app.
        if (output.contains("adaptive_sync") && output.at("adaptive_sync").is_null()) {
          add("output.vrr", "settings.displays.vrr-unreported");
        }
        const auto& scanout = lookup(output, "direct_scanout");
        if (lookup(scanout, "active") == false && lookup(scanout, "reason") == "rejected") {
          add("output.direct_scanout", "settings.displays.scanout-rejected");
        }
        if (const auto* state = findOutput(color, *name);
            state && lookup(*state, "enabled") == true && lookup(*state, "hdr_active") == false) {
          const auto& reason = lookup(*state, "fallback_reason");
          if (lookup(*state, "hdr_requested") == true
              && reason.is_string()
              && !reason.get_ref<const std::string&>().empty()) {
            add("output.hdr", hdrMessage(reason));
          }
          const auto& depth = lookup(*state, "bit_depth_fallback_reason");
          if (lookup(*state, "bit_depth") == 10
              && lookup(*state, "bit_depth_active") == false
              && depth.is_string()
              && !depth.get_ref<const std::string&>().empty()) {
            add("output.bit_depth", "settings.displays.depth-fallback");
          }
        }
        if (const auto* state = findOutput(tearing, *name); state
            && lookup(*state, "allowed") == true
            && lookup(*state, "requested") == true
            && lookup(*state, "last_commit_tearing") == false) {
          const auto& reason = lookup(*state, "fallback_reason");
          if (reason == "backend rejected async page flip"
              || reason == "async page flip commit failed"
              || reason == "recovered with regular page flip"
              || reason == "async page flip was not presented") {
            add("output.tearing", "settings.displays.tearing-rejected");
          }
        }
      }
      return feedback;
    }

    bool requested(const Model& model, std::size_t index, const Setting& field) {
      const auto& value = model.outputValueAt(field, index);
      if (const auto* enabled = std::get_if<bool>(&value)) {
        return *enabled;
      }
      return value != field.initial;
    }

    bool edited(const Model& model, std::size_t index, const Setting& field) {
      const auto& saved = model.displays().outputs[index];
      const auto& draft = model.displayDraft().outputs[index];
      const auto old = saved.find(field.id), next = draft.find(field.id);
      return old == saved.end() ? next != draft.end() : next == draft.end() || old->second != next->second;
    }
  } // namespace

  DisplayFeedback readDisplayFeedback(std::string_view socket, const json* inventory) {
    const auto until = std::chrono::steady_clock::now() + kFeedbackTimeout;
    if (inventory) {
      return collect(socket, *inventory, until);
    }
    const auto outputs = ipc::outputs(socket, until);
    return outputs ? collect(socket, *outputs, until) : DisplayFeedback{};
  }

  std::string_view displayHint(const DisplayFeedback& feedback, const Model& model, const Setting& field) {
    const auto index = model.selectedDisplay();
    if (field.page == "displays" && index < model.monitors().size() && model.displayEnabled(index)) {
      for (const auto& issue : feedback) {
        if (issue.output == model.monitors()[index].name
            && issue.field == field.id
            && !edited(model, index, field)
            && requested(model, index, field)) {
          return issue.messageKey;
        }
      }
    }
    return {};
  }

  bool DisplayIssue::affectsPreview(const Model& model, bool alreadyPresent) const {
    const auto& monitors = model.monitors();
    const auto it = std::ranges::find(monitors, output, &Monitor::name);
    if (it == monitors.end()) {
      return false;
    }
    const auto index = static_cast<std::size_t>(it - monitors.begin());
    const auto& control = setting(field);
    // A mode change can cause a new color fallback even when the HDR control itself was untouched.
    return model.displayEnabled(index)
        && requested(model, index, control)
        && (edited(model, index, control)
            || (!alreadyPresent && model.displayDraft().outputs[index] != model.displays().outputs[index]));
  }
} // namespace pollen::umbriel
