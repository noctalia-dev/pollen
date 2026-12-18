#include "umbriel/store.h"

#include "core/log.h"
#include "umbriel-ipc/client.h"
#include "umbriel/document.h"

#include <algorithm>
#include <set>

namespace pollen::umbriel {
  namespace {
    ipc::Deadline deadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(1); }

    Result
    populate(Model& model, const Json& base, const Json& saved, bool editable, const std::vector<Monitor>& outputs) {
      model.registry.discard(Owner::Compositor);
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
        if (!field.globalOverride()) {
          continue;
        }
        auto inherited = readValue(base, field.id, field);
        auto local = readValue(saved, field.id, field);
        // A per-axis table replaces a scalar, so an omitted axis then uses Umbriel's 1.0.
        if (field.id.contains(".scroll_factor.") && local && !*local) {
          const auto parent = field.id.substr(0, field.id.rfind('.'));
          if (atPath(base, parent).is_number() && atPath(saved, parent).is_object()) {
            local = 1.0;
          }
        }
        if (!inherited || !local || !model.registry.load(field.id, std::move(*inherited), std::move(*local))) {
          // Keep the original value in the IPC layers and isolate the failure to its control.
          logWarn("Unsupported Umbriel value for {}", field.id);
          model.registry.markUnsupported(field.id);
        }
      }
      model.updateMotion();
      if (!editable) {
        model.bindings = {};
        model.collections = defaultCollections();
        return {};
      }
      const auto modifier = std::get<std::string>(model.get("general.mod_key"));
      if (auto result = readBindings(model.bindings, saved, base, modifier); !result) {
        return result;
      }
      if (auto result = readCollections(model.collections, saved, base); !result) {
        return result;
      }
      return readOutputs(model, saved, base, outputs);
    }

    void
    applyEdits(Json& next, const Json& base, const SettingsRegistry& registry, const SettingsRegistry::Edits& edits) {
      for (const auto& [id, value] : edits) {
        if (!id.contains(".scroll_factor.")) {
          patch(next, id, value ? encode(*value) : Json(nullptr));
          continue;
        }
        // Switching a scalar to a table resets an omitted axis to 100%. Keep both axes together.
        const auto path = id.substr(0, id.rfind('.'));
        const auto& baseFactor = atPath(base, path);
        const auto& x = registry.find(path + ".horizontal")->overrideValue;
        const auto& y = registry.find(path + ".vertical")->overrideValue;
        if (!x && !y) {
          patch(next, path, nullptr);
        } else {
          const auto fallback = baseFactor.is_number() ? baseFactor : Json(nullptr);
          patch(next, path + ".horizontal", x ? encode(*x) : fallback);
          patch(next, path + ".vertical", y ? encode(*y) : fallback);
        }
      }
    }

    std::string segment(const std::string& key) {
      return key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == key.npos
          ? key
          : Json(key).dump();
    }

    // Only touch edited paths. Bindings and ordered lists are indivisible (shortcutsAndRules).
    Result changes(
        const Json& before, const Json& after, const Json& current, Json& set, Json& unset, const std::string& path = {}
    ) {
      std::set<std::string> keys;
      for (const auto* layer : {&before, &after}) {
        for (const auto& [key, value] : layer->items()) {
          keys.insert(key);
        }
      }
      for (const auto& key : keys) {
        const auto& from = lookup(before, key);
        const auto& to = lookup(after, key);
        const auto& live = lookup(current, key);
        if (from == to || live == to) {
          continue;
        }
        const auto id = path.empty() ? segment(key) : path + "." + segment(key);
        if (path != "keybinds"
            && (from.is_object() || from.is_null())
            && (to.is_object() || to.is_null())
            && (live.is_object() || live.is_null())) {
          if (auto result = changes(from, to, live, set, unset, id); !result) {
            return result;
          }
          continue;
        }
        if (live != from) {
          return std::unexpected("Another change was saved for " + id);
        }
        // Umbriel merges tables recursively. Clear stale options before replacing a shortcut table.
        if (to.is_null() || (from.is_object() && to.is_object())) {
          unset.push_back(id);
        }
        if (!to.is_null()) {
          set[id] = to;
        }
      }
      return {};
    }
  } // namespace

  StringList Store::ruleTargets(std::string_view page) const {
    // Suggestions are optional. Manual matching stays available if the listing fails.
    if (!writable()) {
      return {};
    }
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
    const auto entries = page == "layers" ? ipc::layers(m_socket, until) : ipc::windows(m_socket, until);
    if (!entries) {
      return {};
    }
    std::set<std::string> names;
    for (const auto& entry : *entries) {
      const auto& id = lookup(entry, page == "layers" ? "namespace" : "app_id");
      if (id.is_string() && !id.get_ref<const std::string&>().empty()) {
        names.insert(id.get<std::string>());
      }
    }
    return {names.begin(), names.end()};
  }

  Store::ReadResult Store::read() {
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
    if (model.displayDirty() || model.ruleDraft) {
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
      return false;
    }
    const auto selected = [&](std::size_t old) -> std::size_t {
      if (old >= model.monitors().size() || !snapshot.monitors) {
        return old;
      }
      const auto& monitors = *snapshot.monitors;
      const auto it = std::ranges::find(monitors, model.monitors()[old].name, &Monitor::name);
      return static_cast<std::size_t>(it - monitors.begin());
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
    m_inventory = monitors;
    model = std::move(candidate);
    m_socket = std::move(snapshot.socket);
    m_runtime = !layers.at("runtime_overrides").empty();
    m_base = std::move(base);
    m_saved = std::move(layers.at("overrides"));
    m_path = path.is_string() ? path.get<std::string>() : std::string{};
    return {};
  }

  std::expected<Store::Preview, std::string> Store::previewDisplays(const Model& model) {
    if (!writable() || !model.displayDirty() || model.displayPreviewing() || !m_preview.is_null()) {
      return std::unexpected("Display preview unavailable");
    }
    if (model.displayLayout().empty()) {
      return std::unexpected("At least one display must remain enabled");
    }
    auto snapshot = read();
    if (!snapshot) {
      return std::unexpected(snapshot.error());
    }
    const auto& layers = snapshot->layers;
    if (snapshot->socket != m_socket
        || layers.at("overrides_path") != m_path
        || layers.at("base") != m_base
        || lookup(layers.at("overrides"), "output") != lookup(m_saved, "output")
        || !snapshot->monitors
        || *snapshot->monitors != m_inventory) {
      return Preview::Outdated;
    }
    if (layers.at("runtime_overrides").contains("output")) {
      return Preview::RuntimeConflict;
    }

    // Compare just the display draft. Workspace edits also use [output] and must stay out of the preview.
    auto before = m_saved, after = m_saved;
    if (auto result = writeOutputs(model, model.displays(), before); !result) {
      return std::unexpected(result.error());
    }
    if (auto result = writeOutputs(model, model.displayDraft(), after); !result) {
      return std::unexpected(result.error());
    }
    auto preview = Json::object();
    auto kind = Preview::Live;
    for (const auto& monitor : model.monitors()) {
      const auto& name = monitor.configName;
      const auto& old = lookup(lookup(before, "output"), name);
      const auto& next = lookup(lookup(after, "output"), name);
      for (const auto& [key, value] : next.items()) {
        if (value != lookup(old, key)) {
          preview[name][key] = value;
        }
      }
      for (const auto& [key, value] : old.items()) {
        if (!next.contains(key)) {
          const auto& inherited = lookup(lookup(lookup(m_base, "output"), name), key);
          if (inherited.is_null()) {
            // A runtime overlay cannot express absence (e.g. automatic placement).
            kind = Preview::IncludesResets;
          } else {
            preview[name][key] = inherited;
          }
        }
      }
    }
    if (!preview.empty()) {
      m_preview = std::move(preview);
      if (auto result = ipc::setRuntimeOutputs(m_socket, m_preview, deadline()); !result) {
        // A lost reply can still mean the compositor applied the change.
        if (auto rollback = endDisplayPreview(); !rollback) {
          return std::unexpected(rollback.error());
        }
        return std::unexpected(result.error());
      }
    }
    return kind;
  }

  Result Store::keepDisplays(Model& model) {
    if (!model.displayPreviewing()) {
      return std::unexpected("No display preview to keep");
    }
    // Hotplug can remove the only usable screen between Preview and Keep.
    auto inventory = ipc::outputs(m_socket, deadline());
    if (!inventory) {
      return std::unexpected(inventory.error());
    }
    const auto sameOutput = [](const Monitor& a, const Monitor& b) {
      return a.name == b.name && a.configName == b.configName;
    };
    try {
      if (!std::ranges::is_permutation(readMonitors(*inventory), m_inventory, sameOutput)) {
        return std::unexpected("Connected displays changed during preview");
      }
    } catch (const Json::exception& e) {
      return std::unexpected(e.what());
    }
    // Don't let an unrelated save retry a rejected layout.
    auto candidate = model;
    candidate.keepDisplays();
    if (auto result = save(candidate); !result) {
      return result;
    }
    model.keepDisplays();
    return {};
  }

  Result Store::endDisplayPreview() {
    if (m_preview.is_null()) {
      return {};
    }
    auto current = ipc::configDump(m_socket, deadline());
    if (!current) {
      return std::unexpected(current.error());
    }
    const auto& outputs = lookup(current->at("runtime_overrides"), "output");
    if (!outputs.is_null()) {
      if (outputs != m_preview || current->at("overrides_path") != m_path) {
        m_preview = nullptr;
        return std::unexpected("Runtime display settings changed during preview");
      }
      if (auto result = ipc::unsetRuntimeOutputs(m_socket, deadline()); !result) {
        return std::unexpected(result.error());
      }
    }
    m_preview = nullptr;
    return {};
  }

  Result Store::save(Model& model) {
    if (!writable()) {
      return std::unexpected("Umbriel requires --overrides to save settings");
    }
    if (auto result = model.registry.validate(model.bindings, model.collections); !result) {
      return result;
    }
    auto next = m_saved;
    writeBindings(model.bindings, next, m_base);
    if (auto result = writeCollections(model.collections, next, m_base); !result) {
      return result;
    }
    if (auto result = writeOutputs(model, model.displays(), next); !result) {
      return result;
    }
    return model.registry.save(
        Owner::Compositor,
        [&](const auto& edits) -> Result {
          applyEdits(next, m_base, model.registry, edits);
          auto current = ipc::configDump(m_socket, deadline());
          if (!current) {
            return std::unexpected(current.error());
          }
          if (current->at("overrides_path") != m_path || current->at("base") != m_base) {
            return std::unexpected("Umbriel configuration changed. Reload before saving.");
          }
          if (!model.displayPreviewing()
              && !m_preview.is_null()
              && lookup(current->at("runtime_overrides"), "output") != m_preview) {
            return std::unexpected("Display preview changed before confirmation");
          }
          auto set = Json::object(), unset = Json::array();
          if (auto result = changes(m_saved, next, current->at("overrides"), set, unset); !result) {
            return result;
          }
          if (!set.empty() || !unset.empty()) {
            auto result = ipc::configOverrides(m_socket, set, unset, deadline());
            if (!result) {
              return std::unexpected(result.error());
            }
          }
          m_saved = std::move(next);
          for (auto& [page, group] : model.collections) {
            if (group.changed()) {
              group.overridden = !atPath(m_saved, group.path()).is_null();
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
