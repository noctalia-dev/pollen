#include "umbriel/store.h"

#include "core/log.h"
#include "umbriel-ipc/client.h"
#include "umbriel/document.h"

#include <set>

namespace pollen::umbriel {
  namespace {
    ipc::Deadline deadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(1); }

    Result populate(Model& model, const Json& base, const Json& saved, bool editable, const Json& outputs) {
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

  Result Store::load(Model& model) {
    m_path.clear();
    m_socket = ipc::socketPath();
    if (m_socket.empty()) {
      return std::unexpected("No Umbriel socket");
    }
    auto dump = ipc::configDump(m_socket, deadline());
    if (!dump) {
      return std::unexpected(dump.error());
    }
    const auto& path = dump->at("overrides_path");
    auto candidate = model;
    try {
      // Runtime overrides are temporary. Keep them out of the editable model and its reset values.
      const auto& base = dump->at(path.is_null() ? "effective" : "base");
      // The inventory supplies identities and supported modes. Only the config layers supply edits.
      Json outputs;
      if (path.is_string()) {
        if (auto inventory = ipc::outputs(m_socket, deadline())) {
          outputs = std::move(*inventory);
        }
      }
      if (auto result = populate(candidate, base, dump->at("overrides"), path.is_string(), outputs); !result) {
        return result;
      }
    } catch (const Json::exception& e) {
      return std::unexpected(e.what());
    }
    model = std::move(candidate);
    m_runtime = !dump->at("runtime_overrides").empty();
    m_base = std::move(dump->at("base"));
    m_saved = std::move(dump->at("overrides"));
    if (path.is_string()) {
      m_path = path.get<std::string>();
    }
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
    if (auto result = writeOutputs(model, next); !result) {
      return result;
    }
    return model.registry.save(
        Owner::Compositor,
        [&](const auto& edits) -> Result {
          for (const auto& [id, value] : edits) {
            patch(next, id, value ? encode(*value) : Json(nullptr));
          }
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
