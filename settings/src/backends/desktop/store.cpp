#include "backends/desktop/store.h"

#include "backends/config_document.h"
#include "backends/desktop/bars.h"
#include "backends/desktop/notification_filters.h"
#include "core/log.h"
#include "pollen-desktop-ipc/bar.h"
#include "pollen-desktop-ipc/client.h"
#include "pollen-desktop-ipc/config_keys.h"
#include "pollen-desktop-ipc/control_center.h"
#include "pollen-desktop-ipc/dock.h"
#include "pollen-desktop-ipc/fonts.h"
#include "pollen-desktop-ipc/gtk.h"

#include <algorithm>
#include <limits>

namespace pollen::desktop {
  namespace {
    ipc::Deadline deadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(2); }

    std::expected<std::optional<ConfigValue>, std::string> readValue(const std::string& key, const Json& node) {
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
      if (node.is_array()) {
        StringList values;
        for (const auto& item : node) {
          const auto& id = key == "shell.session.actions" ? lookup(item, "action")
              : key == "plugins.source"                   ? lookup(item, "name")
                                                          : item;
          if (!id.is_string()) {
            return std::unexpected("Expected a list of names");
          }
          if (key != "plugins.source" || lookup(item, "enabled") != false) {
            values.push_back(id.get<std::string>());
          }
        }
        return values;
      }
      return std::unexpected("Unsupported Desktop setting");
    }

    // Only the order and membership are editable. Keep each action's shortcut, command and styling.
    Json writeValue(const std::string& key, const ConfigValue& value, const Json& effective) {
      if (key == "plugins.source") {
        auto sources = effective;
        for (auto& source : sources) {
          source["enabled"] = std::ranges::contains(std::get<StringList>(value), source.at("name").get<std::string>());
        }
        return sources;
      }
      if (key != "shell.session.actions") {
        return encode(value);
      }
      constexpr auto member = "action";
      auto result = Json::array();
      for (const auto& name : std::get<StringList>(value)) {
        auto entry = std::ranges::find_if(effective, [&](const Json& item) { return lookup(item, member) == name; });
        result.push_back(entry == effective.end() ? Json{{member, name}} : *entry);
      }
      return result;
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

  } // namespace

  std::vector<Model::AppTemplate> builtinTemplates(const std::string& socket) {
    std::vector<Model::AppTemplate> catalog;
    auto reply = ipc::templates(socket, deadline());
    if (!reply) {
      logWarn("Desktop template catalog unavailable: {}", reply.error());
      return catalog;
    }
    for (const auto& entry : *reply) {
      const auto& id = lookup(entry, "id");
      if (!id.is_string()
          || id.get_ref<const std::string&>().empty()
          || std::ranges::contains(catalog, id.get_ref<const std::string&>(), &Model::AppTemplate::id)) {
        continue;
      }
      Model::AppTemplate app{.id = id.get<std::string>()};
      const auto& name = lookup(entry, "name");
      app.name = name.is_string() && !name.get_ref<const std::string&>().empty() ? name.get<std::string>() : app.id;
      const auto& outputs = lookup(entry, "outputs");
      if (outputs.is_array()) {
        for (const auto& path : outputs) {
          if (path.is_string()) {
            app.outputs.push_back(path.get<std::string>());
          }
        }
      }
      catalog.push_back(std::move(app));
    }
    std::ranges::sort(catalog, {}, &Model::AppTemplate::name);
    return catalog;
  }

  namespace {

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

    void loadField(Model& model, const Setting& field, const Store::Snapshot& snapshot) {
      const auto& saved = atPath(snapshot.overrides, field.id);
      if (field.id == kNotificationFilters) {
        try {
          const bool overridden = !saved.is_null() || !atPath(snapshot.overrides, kFilterOrder).is_null();
          auto effective = readFilters(snapshot.effective);
          if (overridden) {
            model.state.load(field.id, readFilters(snapshot.base), std::move(effective));
          } else {
            model.state.load(field.id, std::move(effective), std::nullopt);
          }
        } catch (const Json::exception&) {
          model.state.markUnsupported(field.id);
        }
        return;
      }
      const auto& effective = atPath(snapshot.effective, field.id);
      auto inherited = readValue(field.id, saved.is_null() ? effective : atPath(snapshot.base, field.id));
      auto local = readValue(field.id, saved.is_null() ? saved : effective);
      if (!inherited || !local || !model.state.load(field.id, std::move(*inherited), std::move(*local))) {
        logWarn("Unsupported desktop value for {}", field.id);
        model.state.markUnsupported(field.id);
      }
    }
  } // namespace

  Store::Store(std::string socket) : m_socket(socket.empty() ? ipc::socketPath() : std::move(socket)) {}

  const Json& Store::pluginSources() const { return atPath(m_snapshot.effective, "plugins.source"); }

  std::string Store::iconTheme(const Model& model) const {
    const auto& id = std::get<std::string>(model.get("shell.icon_theme"));
    return id.empty() ? systemIconTheme() : id;
  }

  Store::ReadResult Store::read() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    auto result = ipc::configDump(m_socket, deadline());
    if (!result) {
      return std::unexpected(result.error());
    }
    const auto& fonts = lookup(*result, ipc::fonts::system);
    return Snapshot{
        .path = result->at(ipc::configKey::overridesPath).get<std::string>(),
        .wallpaper = result->value("wallpaper_path", ""),
        .systemIconTheme = result->value(ipc::gtk::systemIconTheme, ""),
        .systemFonts = fonts.is_object()
            ? text::
                  FontFamilies{fonts.value(ipc::fonts::family, "sans-serif"), fonts.value(ipc::fonts::monospace, "monospace")}
            : text::FontFamilies{},
        .base = std::move(result->at(ipc::configKey::base)),
        .overrides = std::move(result->at(ipc::configKey::overrides)),
        .effective = std::move(result->at(ipc::configKey::effective)),
        .palette = themePalette(m_socket),
        .magnifiedDocks = std::move((*result)[ipc::dock::kMagnifiedDocks]),
        .widgetTypes = std::move((*result)["widget_types"]),
        .pluginTypes = std::move((*result)["plugin_types"]),
        .homeControls = std::move((*result)[ipc::control_center::kControls]),
        .widgetActions = std::move((*result)[ipc::widget_actions::root]),
        .barBaseline = std::move((*result)[ipc::kBarBaseline]),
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
    model.systemFonts = snapshot.systemFonts;
    if (!writable()) {
      model.palettes = paletteNames(m_socket);
      model.builtinTemplates = builtinTemplates(m_socket);
    }
    const auto& sources = atPath(snapshot.effective, "plugins.source");
    if (sources != pluginSources()) {
      ++m_pluginSourceRevision;
    }
    model.pluginSources.clear();
    for (const auto& source : sources) {
      const auto& name = lookup(source, "name");
      if (name.is_string()) {
        model.pluginSources.push_back(name.get<std::string>());
      }
    }
    if (snapshot.widgetTypes != m_snapshot.widgetTypes
        || snapshot.pluginTypes != m_snapshot.pluginTypes
        || model.widgetTypes.empty()) {
      loadWidgetCatalog(model, snapshot.widgetTypes, snapshot.pluginTypes);
    }
    namespace home = ipc::control_center;
    model.homeControls.clear();
    if (snapshot.homeControls.is_array()) {
      for (const auto& item : snapshot.homeControls) {
        const auto& id = lookup(item, home::kId);
        const auto& label = lookup(item, home::kLabel);
        const auto& icon = lookup(item, home::kIcon);
        const auto& presentation = lookup(item, home::kPresentation);
        const auto& available = lookup(item, home::kAvailable);
        if (!id.is_string()
            || id.get_ref<const std::string&>().empty()
            || !label.is_string()
            || !icon.is_string()
            || !available.is_boolean()
            || (presentation != home::kTile && presentation != home::kCard)
            || std::ranges::contains(model.homeControls, id.get_ref<const std::string&>(), &Model::HomeControl::id)) {
          continue;
        }
        model.homeControls.push_back({id, label, icon, presentation == home::kTile, available});
      }
    }
    model.state.discard(Storage::Desktop);
    for (const auto& field : settings()) {
      if (field.storage == Storage::Desktop) {
        loadField(model, field, snapshot);
      }
    }
    loadBars(model, snapshot);
    m_snapshot = std::move(snapshot);
  }

  Result Store::save(Model& model) {
    if (!writable()) {
      return std::unexpected("Desktop configuration is not writable");
    }
    StringList saved;
    auto written = model.state.save(
        Storage::Desktop,
        [this, &model, &saved](const SettingsState::Edits& edits) -> Result {
          auto current = read();
          if (!current) {
            return std::unexpected(current.error());
          }
          if (current->path != m_snapshot.path) {
            return std::unexpected("Desktop overrides path changed");
          }
          auto pending = Json::object();
          for (const auto& [key, value] : edits) {
            if (key == kNotificationFilters) {
              const auto& inherited = model.state.find(key)->inherited;
              if (!inherited) {
                return std::unexpected("Notification filters have not been loaded");
              }
              appendFilterEdits(pending, value, std::get<NotificationFilters>(*inherited));
              continue;
            }
            pending[key] = value ? writeValue(key, *value, atPath(m_snapshot.effective, key)) : Json(nullptr);
          }
          if (model.barsPending()) {
            if (auto result = appendBarEdits(model, m_snapshot, *current, pending); !result) {
              return result;
            }
          }
          // A move depends on both columns even when one side did not change.
          constexpr auto left = "control_center.home_left", right = "control_center.home_right";
          if (pending.contains(left) != pending.contains(right)) {
            const std::string partner = pending.contains(left) ? right : left;
            if (atPath(current->base, partner) != atPath(m_snapshot.base, partner)
                || atPath(current->overrides, partner) != atPath(m_snapshot.overrides, partner)) {
              return std::unexpected("Desktop setting changed: " + partner);
            }
          }
          auto set = Json::object(), unset = Json::array();
          for (const auto& [key, next] : pending.items()) {
            const auto& live = atPath(current->overrides, key);
            if (atPath(current->base, key) != atPath(m_snapshot.base, key)
                || (live != next && live != atPath(m_snapshot.overrides, key))) {
              return std::unexpected("Desktop setting changed: " + key);
            }
            if (live == next) {
              // Reclaiming an unused widget clears its table before setting its type (desktop_schema_test).
              bool cleared = false;
              for (auto dot = key.find('.'); dot != key.npos; dot = key.find('.', dot + 1)) {
                const auto parent = pending.find(std::string_view(key).substr(0, dot));
                if (parent != pending.end() && parent->is_null()) {
                  cleared = true;
                  break;
                }
              }
              if (!cleared) {
                continue;
              }
            }
            if (!next.is_null()) {
              // Object writes merge. Replace the override table to drop removed rules and cleared fields.
              if (key == kNotificationFilters && !live.is_null()) {
                unset.push_back(key);
              }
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
            current->overrides = std::move(result->at(ipc::configKey::overrides));
            current->effective = std::move(result->at(ipc::configKey::effective));
            current->magnifiedDocks = std::move((*result)[ipc::dock::kMagnifiedDocks]);
            for (const auto* key : {ipc::widget_actions::instances, ipc::widget_actions::monitors}) {
              auto& defaults = (*result)[ipc::widget_actions::root][key];
              if (defaults.is_object()) {
                current->widgetActions[key] = std::move(defaults);
              }
            }
            // Theme edits resolve synchronously in the daemon; show them without waiting for a refresh.
            if (!edits.empty()) {
              if (auto palette = ipc::themePalette(m_socket, deadline())) {
                m_snapshot.palette = std::move(*palette);
              }
            }
          }
          if (model.barsPending()) {
            loadBars(model, *current);
            m_snapshot.magnifiedDocks = std::move(current->magnifiedDocks);
            m_snapshot.widgetActions = std::move(current->widgetActions);
            m_snapshot.barBaseline = std::move(current->barBaseline);
            for (auto [before, after] :
                 {std::pair{&m_snapshot.base, &current->base}, std::pair{&m_snapshot.overrides, &current->overrides},
                  std::pair{&m_snapshot.effective, &current->effective}}) {
              for (const auto* key : {"bar", "widget", "plugin_settings"}) {
                if (after->contains(key)) {
                  (*before)[key] = std::move(after->at(key));
                } else {
                  before->erase(key);
                }
              }
            }
          }
          // Keep unrelated edits visible to the next refresh (desktop_store_test).
          for (const auto& [key, _] : edits) {
            if (key == "plugins.source") {
              ++m_pluginSourceRevision;
            }
            if (key == kNotificationFilters) {
              patch(m_snapshot.overrides, kFilterOrder, atPath(current->overrides, kFilterOrder));
              patch(m_snapshot.effective, kFilterOrder, atPath(current->effective, kFilterOrder));
            }
            patch(m_snapshot.overrides, key, atPath(current->overrides, key));
            patch(m_snapshot.effective, key, atPath(current->effective, key));
            saved.push_back(key);
          }
          return {};
        },
        model.barsPending()
    );
    // The desktop drops overrides that change nothing, and knows the value a removed one leaves behind.
    if (written) {
      for (const auto& key : saved) {
        loadField(model, setting(key), m_snapshot);
      }
    }
    return written;
  }
} // namespace pollen::desktop
