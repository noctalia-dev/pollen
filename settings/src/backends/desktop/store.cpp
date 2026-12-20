#include "backends/desktop/store.h"

#include "backends/config_document.h"
#include "backends/desktop/bars.h"
#include "core/log.h"
#include "pollen-desktop-ipc/client.h"

#include <algorithm>
#include <limits>

namespace pollen::desktop {
  namespace {
    ipc::Deadline deadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(2); }

    std::expected<std::optional<ConfigValue>, std::string> readValue(const Json& node) {
      if (node.is_null()) {
        return std::nullopt;
      }
      if (node.is_boolean()) {
        return node.get<bool>();
      }
      if (node.is_string()) {
        return node.get<std::string>();
      }
      if (node.is_number_float()) {
        return node.get<double>();
      }
      if (node.is_number_integer()
          && node >= std::numeric_limits<int>::min()
          && node <= std::numeric_limits<int>::max()) {
        return node.get<int>();
      }
      return std::unexpected("Expected a scalar");
    }

    // Colors are cosmetic: Settings falls back to its bundled palette.
    Json themePalette(const std::string& socket) {
      auto reply = ipc::themePalette(socket, deadline());
      if (!reply) {
        logWarn("Desktop palette unavailable: {}", reply.error());
        return nullptr;
      }
      return std::move(*reply);
    }

    StringList paletteNames(const std::string& socket) {
      StringList names;
      if (auto reply = ipc::palettes(socket, deadline())) {
        names.reserve(reply->size());
        for (const auto& entry : *reply) {
          const auto& name = lookup(entry, "name");
          if (name.is_string()) {
            names.push_back(name.get<std::string>());
          }
        }
      }
      // The built-in default is available even when palette discovery fails.
      if (names.empty()) {
        names.emplace_back("Pollen");
      }
      return names;
    }
  } // namespace

  Store::Store(std::string socket) : m_socket(socket.empty() ? ipc::socketPath() : std::move(socket)) {}

  Store::ReadResult Store::read() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    auto result = ipc::configDump(m_socket, deadline());
    if (!result) {
      return std::unexpected(result.error());
    }
    return Snapshot{
        .path = result->at("overrides_path").get<std::string>(),
        .base = std::move(result->at("base")),
        .overrides = std::move(result->at("overrides")),
        .effective = std::move(result->at("effective")),
        .palette = themePalette(m_socket),
    };
  }

  Result Store::load(Model& model) {
    auto snapshot = read();
    if (!snapshot) {
      return std::unexpected(snapshot.error());
    }
    apply(model, std::move(*snapshot));
    return {};
  }

  std::expected<bool, std::string> Store::refresh(Model& model, Snapshot snapshot) {
    if (snapshot == m_snapshot || model.state.pending(Storage::Desktop) || model.barsPending()) {
      return false;
    }
    apply(model, std::move(snapshot));
    return true;
  }

  void Store::apply(Model& model, Snapshot snapshot) {
    if (!writable()) {
      model.palettes = paletteNames(m_socket);
    }
    model.state.discard(Storage::Desktop);
    for (const auto& field : settings()) {
      if (field.storage != Storage::Desktop) {
        continue;
      }
      const auto& saved = atPath(snapshot.overrides, field.id);
      const auto& effective = atPath(snapshot.effective, field.id);
      const auto& base = atPath(snapshot.base, field.id);
      // An implicit default can change when sibling keys are set (idle timers, desktop_schema_test).
      auto inherited = readValue(saved.is_null() ? effective : base);
      auto local = readValue(saved.is_null() ? saved : effective);
      if (!inherited
          || !local
          || !model.state.load(field.id, std::move(*inherited), std::move(*local), !base.is_null())) {
        logWarn("Unsupported desktop value for {}", field.id);
        model.state.markUnsupported(field.id);
      }
    }
    loadBars(model, snapshot);
    m_snapshot = std::move(snapshot);
  }

  Result Store::save(Model& model) {
    if (!writable()) {
      return std::unexpected("Desktop configuration is not writable");
    }
    return model.state.save(
        Storage::Desktop,
        [this, &model](const SettingsState::Edits& edits) -> Result {
          auto current = read();
          if (!current) {
            return std::unexpected(current.error());
          }
          if (current->path != m_snapshot.path) {
            return std::unexpected("Desktop overrides path changed");
          }
          auto pending = Json::object();
          for (const auto& [key, value] : edits) {
            pending[key] = value ? encode(*value) : Json(nullptr);
          }
          if (model.barsPending()) {
            if (auto result = appendBarEdits(model, m_snapshot, *current, pending); !result) {
              return result;
            }
          }
          auto set = Json::object(), unset = Json::array();
          for (auto& [key, next] : pending.items()) {
            const auto& live = atPath(current->overrides, key);
            if (atPath(current->base, key) != atPath(m_snapshot.base, key)
                || (live != next && live != atPath(m_snapshot.overrides, key))) {
              return std::unexpected("Desktop setting changed: " + key);
            }
            if (live == next) {
              continue;
            }
            if (!next.is_null()) {
              set[key] = std::move(next);
            } else {
              unset.push_back(key);
            }
          }
          if (!set.empty() || !unset.empty()) {
            auto result = ipc::configOverrides(m_socket, set, unset, false, deadline());
            if (!result) {
              return std::unexpected(result.error());
            }
            current->overrides = std::move(result->at("overrides"));
            current->effective = std::move(result->at("effective"));
            // Theme edits resolve synchronously in the daemon; show them without waiting for a refresh.
            if (!edits.empty()) {
              if (auto palette = ipc::themePalette(m_socket, deadline())) {
                m_snapshot.palette = std::move(*palette);
              }
            }
          }
          if (model.barsPending()) {
            loadBars(model, *current);
            for (auto [before, after] :
                 {std::pair{&m_snapshot.base, &current->base}, std::pair{&m_snapshot.overrides, &current->overrides},
                  std::pair{&m_snapshot.effective, &current->effective}}) {
              for (const auto* key : {"bar", "widget"}) {
                if (after->contains(key)) {
                  (*before)[key] = std::move(after->at(key));
                } else {
                  before->erase(key);
                }
              }
            }
          }
          // Keep unrelated edits and daemon normalization visible to the next refresh (desktop_store_test).
          for (const auto& [key, value] : edits) {
            const auto& saved = atPath(current->overrides, key);
            patch(m_snapshot.overrides, key, saved);
            patch(m_snapshot.effective, key, value ? saved : atPath(m_snapshot.base, key));
          }
          return {};
        },
        model.barsPending()
    );
  }
} // namespace pollen::desktop
