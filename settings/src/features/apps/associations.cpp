#include "features/apps/associations.h"

#include "core/log.h"
#include "i18n/i18n.h"
#include "icons/desktop_entry.h"
#include "pollen-desktop-ipc/client.h"
#include "util/string_utils.h"

#include <algorithm>
#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <set>

namespace pollen::apps {
  namespace {
    Application describe(GAppInfo* app) {
      const auto* id = g_app_info_get_id(app);
      const auto* name = g_app_info_get_display_name(app);
      Application result{.id = id ? id : "", .name = name ? name : ""};
      auto* icon = g_app_info_get_icon(app);
      if (G_IS_THEMED_ICON(icon)) {
        const auto* names = g_themed_icon_get_names(G_THEMED_ICON(icon));
        if (names && names[0]) {
          result.icon = names[0];
        }
      } else if (G_IS_FILE_ICON(icon)) {
        g_autofree char* path = g_file_get_path(g_file_icon_get_file(G_FILE_ICON(icon)));
        if (path) {
          result.icon = path;
        }
      }
      return result;
    }

    bool compatible(GAppInfo* app, const StringList& required) {
      const auto* types = g_app_info_get_supported_types(app);
      return types
          && !required.empty()
          && g_app_info_should_show(app)
          && std::ranges::all_of(required, [types](const auto& type) { return g_strv_contains(types, type.c_str()); });
    }

    desktop::ipc::Reply terminal(std::optional<std::string_view> id = {}) {
      return desktop::ipc::defaultTerminal(
          desktop::ipc::socketPath(), std::chrono::steady_clock::now() + std::chrono::milliseconds(500), id
      );
    }
  } // namespace

  TypePicker::TypePicker() {
    std::set<std::string> supported;
    g_autolist(GAppInfo) installed = g_app_info_get_all();
    for (auto* item = installed; item; item = item->next) {
      auto* app = G_APP_INFO(item->data);
      if (!g_app_info_get_id(app) || !g_app_info_should_show(app)) {
        continue;
      }
      for (auto* entries = g_app_info_get_supported_types(app); entries && *entries; ++entries) {
        const std::string_view type(*entries);
        if (type.contains('/') && !type.contains('*')) {
          supported.emplace(type);
        }
      }
    }
    // Keep both web schemes under the single browser selector (associations_test).
    for (const auto& scheme : std::get<StringList>(setting("defaults.browser").association)) {
      supported.erase(scheme);
    }
    for (const auto& id : supported) {
      g_autofree char* description = g_content_type_get_description(id.c_str());
      types.emplace_back(id, description ? description : "");
    }
  }

  std::vector<const Type*> TypePicker::matches(std::string_view query) const {
    const auto key = StringUtils::toLower(StringUtils::trimView(query));
    std::string guess;
    if (!key.empty() && !key.contains('/')) {
      const auto name = key.starts_with('.') ? "file" + key : key.contains('.') ? key : "file." + key;
      gboolean uncertain = false;
      g_autofree char* type = g_content_type_guess(name.c_str(), nullptr, 0, &uncertain);
      if (type && !uncertain) {
        guess = type;
      }
    }
    std::vector<const Type*> matches;
    for (const auto& type : types) {
      if (type.id == key || type.id == guess) {
        matches.insert(matches.begin(), &type);
      } else if (
          key.empty()
          || StringUtils::toLower(type.id).contains(key)
          || StringUtils::toLower(type.description).contains(key)
      ) {
        matches.push_back(&type);
      }
    }
    return matches;
  }

  Selection::Selection(std::string fieldKey, std::string heading, Association handler)
      : key(std::move(fieldKey)), title(std::move(heading)), target(std::move(handler)) {
    refresh();
  }

  void Selection::refresh() {
    previous = current(target);
    choices = candidates(target);
    const auto* selected = std::get_if<Application>(&previous);
    candidate = selected ? selected->id : "";
  }

  std::string displayName(const Current& value) {
    if (const auto* app = std::get_if<Application>(&value)) {
      return app->name;
    }
    if (std::holds_alternative<DifferentDefaults>(value)) {
      return i18n::tr("settings.apps.different");
    }
    if (std::holds_alternative<DesktopUnavailable>(value)) {
      return i18n::tr("settings.apps.offline");
    }
    if (std::holds_alternative<Automatic>(value)) {
      return i18n::tr("settings.controls.automatic");
    }
    return i18n::tr("settings.apps.none");
  }

  Current current(const Association& target) {
    if (std::holds_alternative<Terminal>(target)) {
      const auto reply = terminal();
      if (!reply) {
        return DesktopUnavailable{};
      }
      const auto& id = reply->get_ref<const std::string&>();
      if (id.empty()) {
        return Automatic{};
      }
      g_autoptr(GDesktopAppInfo) app = g_desktop_app_info_new(id.c_str());
      return app ? describe(G_APP_INFO(app)) : Application{.id = id, .name = id};
    }
    const auto& types = std::get<StringList>(target);
    if (types.empty()) {
      return {};
    }
    g_autoptr(GAppInfo) first = g_app_info_get_default_for_type(types.front().c_str(), false);
    for (std::size_t i = 1; i < types.size(); ++i) {
      g_autoptr(GAppInfo) other = g_app_info_get_default_for_type(types[i].c_str(), false);
      if ((first == nullptr) != (other == nullptr) || (first && !g_app_info_equal(first, other))) {
        return DifferentDefaults{};
      }
    }
    if (first) {
      return describe(first);
    }
    return {};
  }

  std::vector<Application> candidates(const Association& target) {
    std::vector<Application> choices;
    if (std::holds_alternative<Terminal>(target)) {
      checkDesktopEntryReload();
      for (const auto& app : desktopEntries()) {
        if (app.isTerminalEmulator()) {
          choices.emplace_back(app.id + ".desktop", app.name, app.icon);
        }
      }
    } else {
      g_autolist(GAppInfo) installed = g_app_info_get_all();
      for (auto* item = installed; item; item = item->next) {
        auto* app = G_APP_INFO(item->data);
        if (compatible(app, std::get<StringList>(target))) {
          auto entry = describe(app);
          if (!entry.id.empty() && !entry.name.empty()) {
            choices.push_back(std::move(entry));
          }
        }
      }
    }
    std::ranges::sort(choices, [](const Application& a, const Application& b) {
      const int order = g_utf8_collate(a.name.c_str(), b.name.c_str());
      return order == 0 ? a.id < b.id : order < 0;
    });
    return choices;
  }

  std::expected<void, Error> setDefault(const Association& target, std::string_view id) {
    if (std::holds_alternative<Terminal>(target)) {
      const auto reply = terminal(id);
      if (!reply) {
        logWarn("Cannot save terminal preference: {}", reply.error());
        return std::unexpected(Error::WriteFailed);
      }
      if (reply->get_ref<const std::string&>() != id) {
        return std::unexpected(Error::NotApplied);
      }
      return {};
    }
    // The chosen desktop entry may have changed since the picker opened.
    const auto& types = std::get<StringList>(target);
    g_autoptr(GDesktopAppInfo) info = g_desktop_app_info_new(std::string(id).c_str());
    if (!info || !compatible(G_APP_INFO(info), types)) {
      return std::unexpected(Error::Unavailable);
    }
    for (const auto& type : types) {
      g_autoptr(GError) error = nullptr;
      if (!g_app_info_set_as_default_for_type(G_APP_INFO(info), type.c_str(), &error)) {
        logWarn("Cannot set default for {}: {}", type, error ? error->message : "unknown error");
        return std::unexpected(Error::WriteFailed);
      }
    }
    const auto result = current(target);
    if (const auto* applied = std::get_if<Application>(&result); applied && applied->id == id) {
      return {};
    }
    return std::unexpected(Error::NotApplied);
  }
} // namespace pollen::apps
