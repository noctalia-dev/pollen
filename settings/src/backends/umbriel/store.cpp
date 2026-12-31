#include "backends/umbriel/store.h"

#include "backends/umbriel/document.h"
#include "backends/umbriel/schema.h"
#include "core/log.h"
#include "umbriel-ipc/client.h"

#include <algorithm>
#include <set>

namespace pollen::umbriel {
  namespace {
    ipc::Deadline deadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(1); }

    Result
    populate(Model& model, const Json& base, const Json& saved, bool editable, const std::vector<Monitor>& outputs) {
      model.state.discard(Storage::Compositor);
      std::set<std::string> curves;
      for (const auto* layer : {&base, &saved}) {
        for (const auto* path : {"animation.beziers", "animation.springs"}) {
          for (const auto& [name, definition] : atPath(*layer, path).items()) {
            curves.insert(name);
          }
        }
      }
      model.animationCurves.assign(curves.begin(), curves.end());
      for (const auto& field : settings()) {
        if (field.storage != Storage::Compositor) {
          continue;
        }
        auto inherited = readValue(base, field.id, field);
        auto local = readValue(saved, field.id, field);
        // A per-axis table replaces a scalar, so an omitted axis then uses Umbriel's 1.0.
        if (field.umbriel.scalarParent && local && !*local) {
          const auto parent = field.id.substr(0, field.id.rfind('.'));
          if (atPath(base, parent).is_number() && atPath(saved, parent).is_object()) {
            local = 1.0;
          }
        }
        if (!inherited || !local || !model.state.load(field.id, std::move(*inherited), std::move(*local))) {
          // Keep the original value in the IPC layers and isolate the failure to its control.
          logWarn("Unsupported Umbriel value for {}", field.id);
          model.state.markUnsupported(field.id);
        }
      }
      if (!editable) {
        model.keybinds = {};
        model.collections = defaultCollections();
        return {};
      }
      const auto modifier = std::get<std::string>(model.get("general.mod_key"));
      if (auto result = readKeybinds(model.keybinds, saved, base, modifier); !result) {
        return result;
      }
      if (auto result = readCollections(model.collections, saved, base); !result) {
        return result;
      }
      return readOutputs(model, saved, base, outputs);
    }

    // First: values are read against it. It cannot change while this Umbriel runs, and Settings ends with it.
    Result readSchema(const std::string& socket) {
      if (schemaLoaded()) {
        return {};
      }
      const auto options = ipc::configSchema(socket, deadline());
      if (!options) {
        return std::unexpected("Umbriel does not describe its settings: " + options.error());
      }
      for (const auto& id : applySchema(*options)) {
        logWarn("Setting {} does not match Umbriel", id);
      }
      return {};
    }

    void readActions(const std::string& socket) {
      const auto reply = ipc::actions(socket, deadline());
      if (!reply) {
        logWarn("Umbriel action list unavailable: {}", reply.error());
        return;
      }
      std::vector<ActionInfo> actions;
      try {
        for (const auto& item : *reply) {
          actions.push_back({item.at("name"), item.at("arguments"), item.at("summary"), item.at("group")});
        }
      } catch (const Json::exception& e) {
        logWarn("Unsupported Umbriel action list: {}", e.what());
        return;
      }
      loadActions(std::move(actions));
    }

    void applyEdits(Json& next, const Json& base, const SettingsState& state, const SettingsState::Edits& edits) {
      for (const auto& [id, value] : edits) {
        if (!setting(id).umbriel.scalarParent) {
          patch(next, id, value ? encode(*value) : Json(nullptr));
          continue;
        }
        // Switching a scalar to a table resets an omitted axis to 100%. Keep both axes together.
        const auto path = id.substr(0, id.rfind('.'));
        const auto& baseFactor = atPath(base, path);
        const auto& x = state.find(path + ".horizontal")->overrideValue;
        const auto& y = state.find(path + ".vertical")->overrideValue;
        if (!x && !y) {
          patch(next, path, nullptr);
        } else {
          const auto fallback = baseFactor.is_number() ? baseFactor : Json(nullptr);
          patch(next, path + ".horizontal", x ? encode(*x) : fallback);
          patch(next, path + ".vertical", y ? encode(*y) : fallback);
        }
      }
    }
  } // namespace

  // Umbriel replies to a write after applying it. A modeset can outlast the normal query timeout.
  ipc::Deadline writeDeadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(5); }

  bool Store::matchesDisplays(const Snapshot& snapshot) const {
    return snapshot.socket == m_socket
        && snapshot.layers.at("overrides_path") == m_path
        && snapshot.layers.at("base") == m_base
        && lookup(snapshot.layers.at("overrides"), "output") == lookup(m_saved, "output")
        && snapshot.monitors
        && std::ranges::is_permutation(*snapshot.monitors, m_inventory);
  }

  Store::ReadResult Store::read(bool withFeedback, Json* actualOutputs) {
    Snapshot snapshot{.socket = ipc::socketPath()};
    if (snapshot.socket.empty()) {
      return std::unexpected("No Umbriel socket");
    }
    auto dump = ipc::configDump(snapshot.socket, deadline());
    if (!dump) {
      return std::unexpected(dump.error());
    }
    snapshot.layers = std::move(*dump);
    if (snapshot.layers.at("overrides_path").is_string()) {
      if (auto outputs = ipc::outputs(snapshot.socket, deadline())) {
        try {
          snapshot.monitors = readMonitors(*outputs);
          if (withFeedback) {
            snapshot.feedback = readDisplayFeedback(snapshot.socket, &*outputs);
          }
          if (actualOutputs) {
            *actualOutputs = std::move(*outputs);
          }
        } catch (const Json::exception& e) {
          return std::unexpected(e.what());
        }
      }
    }
    return snapshot;
  }

  Result Store::load(Model& model) {
    m_path.clear();
    auto snapshot = read();
    if (!snapshot) {
      return std::unexpected(snapshot.error());
    }
    // Before the first inventory arrives, Wayland may already know the connected monitors.
    if (snapshot->monitors && snapshot->monitors->empty()) {
      snapshot->monitors.reset();
    }
    return apply(model, std::move(*snapshot));
  }

  std::expected<bool, std::string> Store::refresh(Model& model, Snapshot snapshot) {
    if (model.displayDirty() || model.ruleDraft || model.state.pending(Storage::Compositor)) {
      return false;
    }
    const auto& layers = snapshot.layers;
    const auto& path = layers.at("overrides_path");
    const auto& base = layers.at(path.is_null() ? "effective" : "base");
    if (snapshot.socket == m_socket
        && (path.is_null() ? !writable() : path == m_path)
        && base == m_base
        && layers.at("overrides") == m_saved
        && !layers.at("runtime_overrides").empty() == m_runtime
        && (!snapshot.monitors || *snapshot.monitors == m_inventory)) {
      if (snapshot.feedback && *snapshot.feedback != m_feedback) {
        m_feedback = std::move(*snapshot.feedback);
        return true;
      }
      return false;
    }
    const auto selected = [&](std::size_t old) -> std::size_t {
      if (old >= model.monitors().size() || !snapshot.monitors) {
        return old;
      }
      const auto& monitors = *snapshot.monitors;
      const auto it = std::ranges::find(monitors, model.monitors()[old].name, &Monitor::name);
      return it == monitors.end() ? 0 : static_cast<std::size_t>(it - monitors.begin());
    };
    const auto display = selected(model.selectedDisplay()), workspace = selected(model.workspaceOutput());
    if (auto result = apply(model, std::move(snapshot)); !result) {
      return std::unexpected(result.error());
    }
    model.selectDisplay(display);
    model.selectWorkspaceOutput(workspace);
    return true;
  }

  Result Store::apply(Model& model, Snapshot snapshot) {
    auto& layers = snapshot.layers;
    const auto& path = layers.at("overrides_path");
    // Temporary overrides never become reset values for the editable model.
    auto& base = layers.at(path.is_null() ? "effective" : "base");
    auto candidate = model;
    const auto& monitors = snapshot.monitors ? *snapshot.monitors : model.monitors();
    try {
      if (auto result = readSchema(snapshot.socket); !result) {
        return result;
      }
      if (auto result = populate(candidate, base, layers.at("overrides"), path.is_string(), monitors); !result) {
        return result;
      }
    } catch (const Json::exception& e) {
      return std::unexpected(e.what());
    }
    for (auto& [page, group] : candidate.collections) {
      const auto selected = model.collections.at(page).selected;
      if (selected < group.entries.size()) {
        group.selected = selected;
      }
    }
    // The list cannot change while this Umbriel runs, and Settings ends with it.
    if (path.is_string() && !actionsLoaded()) {
      readActions(snapshot.socket);
    }
    m_inventory = monitors;
    m_feedback = std::move(snapshot.feedback).value_or(DisplayFeedback{});
    model = std::move(candidate);
    m_socket = std::move(snapshot.socket);
    m_runtime = !layers.at("runtime_overrides").empty();
    m_base = std::move(base);
    m_saved = std::move(layers.at("overrides"));
    m_path = path.is_string() ? path.get<std::string>() : std::string{};
    return {};
  }

  Result Store::save(Model& model) {
    if (displays.active()) {
      return std::unexpected("Finish the display preview before saving");
    }
    if (!writable()) {
      return std::unexpected("Umbriel requires --overrides to save settings");
    }
    if (auto result = SettingsState::validateScratchpads(model.keybinds, model.collections); !result) {
      return result;
    }
    auto next = m_saved;
    writeKeybinds(model.keybinds, next, m_base);
    if (auto result = writeCollections(model.collections, next, m_base); !result) {
      return result;
    }
    if (auto result = writeOutputs(model, model.displays(), next); !result) {
      return result;
    }
    return model.state.save(
        Storage::Compositor,
        [&](const auto& edits) -> Result {
          applyEdits(next, m_base, model.state, edits);
          auto current = ipc::configDump(m_socket, deadline());
          if (!current) {
            return std::unexpected(current.error());
          }
          if (current->at("overrides_path") != m_path || current->at("base") != m_base) {
            return std::unexpected("Umbriel configuration changed. Reload before saving.");
          }
          auto set = Json::object(), unset = Json::array();
          if (auto result = changes(m_saved, next, current->at("overrides"), set, unset); !result) {
            return result;
          }
          if (!set.empty() || !unset.empty()) {
            auto result = ipc::configOverrides(m_socket, set, unset, writeDeadline());
            if (!result) {
              return std::unexpected(result.error());
            }
          }
          m_saved = std::move(next);
          for (auto& [page, group] : model.collections) {
            if (group.changed()) {
              group.overridden = !atPath(m_saved, group.path).is_null();
              std::size_t index = 0;
              for (auto& record : group.entries) {
                if (record.source || !record.fields.empty()) {
                  record.source = index++;
                }
              }
            }
          }
          return {};
        },
        next != m_saved
    );
  }
} // namespace pollen::umbriel
