#include "theme/community_templates.h"

#include "config/toml.h"
#include "core/log.h"
#include "net/api.h"
#include "theme/gtk_extensions.h"
#include "theme/template_reload.h"
#include "util/string_utils.h"

#include <algorithm>
#include <format>
#include <nlohmann/json.hpp>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace pollen::desktop::theme {
  namespace {
    constexpr Logger kLog("theme_templates");

    std::string_view field(const nlohmann::json& obj, std::string_view key) {
      const auto it = obj.find(key);
      return it != obj.end() && it->is_string() ? std::string_view(it->get_ref<const std::string&>())
                                                : std::string_view{};
    }

    bool safeFileName(std::string_view name) {
      if (name.empty() || std::ranges::any_of(name, [](unsigned char c) { return c < 32 || c == 127; })) {
        return false;
      }
      for (auto part : name | std::views::split('/')) {
        const std::string_view component(part);
        if (component.empty() || component == "." || component == "..") {
          return false;
        }
      }
      return true;
    }

    bool readFiles(const nlohmann::json& entry, CommunityApp& app) {
      const auto files = entry.find("files");
      if (files == entry.end() || !files->is_array()) {
        return false;
      }
      std::unordered_set<std::string_view> names;
      app.files.reserve(files->size());
      for (const auto& file : *files) {
        const auto name = field(file, "name");
        const auto md5 = field(file, "md5");
        const auto mode = field(file, "mode");
        if (!safeFileName(name)
            || !names.insert(name).second
            || md5.size() != 32
            || md5.find_first_not_of("0123456789abcdefABCDEF") != std::string_view::npos
            || mode.size() != 4
            || mode.front() != '0'
            || mode.find_first_not_of("0246") != std::string_view::npos) {
          return false;
        }
        app.files.push_back({std::string(name), StringUtils::toLower(md5)});
      }
      for (auto name : names) {
        for (auto pos = name.find('/'); pos != std::string_view::npos; pos = name.find('/', pos + 1)) {
          if (names.contains(name.substr(0, pos))) {
            return false;
          }
        }
      }
      return names.contains("template.toml") && names.contains("README.md");
    }

    bool nonempty(std::string_view value) { return !value.contains('\0') && !StringUtils::trimView(value).empty(); }

    std::string_view text(const toml::table& table, std::string_view key) {
      return table[key].value_or(std::string_view{});
    }

    bool validFields(const toml::table& table) {
      for (auto&& [key, value] : table) {
        const auto fieldName = key.str();
        if (fieldName == "enabled") {
          if (!value.is_boolean()) {
            return false;
          }
        } else if (fieldName == "index") {
          if (!value.is_integer() || !value.value<int>()) {
            return false;
          }
        } else if (fieldName == "colors_to_compare") {
          const auto* colors = value.as_array();
          if (!colors || colors->empty()) {
            return false;
          }
          for (const auto& item : *colors) {
            const auto* color = item.as_table();
            if (!color || color->size() != 2 || !nonempty(text(*color, "name")) || !nonempty(text(*color, "color"))) {
              return false;
            }
          }
        } else if (fieldName == "input_path_modes" || fieldName == "output_path" || fieldName == "reload") {
          continue;
        } else if (fieldName == "requires_path" || fieldName == "input_path" || fieldName == kGtkExtension) {
          if (!nonempty(text(table, fieldName))) {
            return false;
          }
        } else {
          return false;
        }
      }
      return true;
    }

    bool readEntry(
        const toml::table& table, ipc::community::TemplateReview& review, std::string_view app, std::string_view id
    ) {
      if (!nonempty(id)) {
        return false;
      }
      const auto shipped = [&](std::string_view path) {
        return !path.starts_with('~') && !path.starts_with("$XDG_") && std::ranges::contains(review.files, path);
      };
      const auto input = text(table, "input_path");
      if (!input.empty() && !shipped(input)) {
        return false;
      }
      if (table.contains("input_path_modes")) {
        const auto* modes = table["input_path_modes"].as_table();
        if (!modes || modes->size() != 2 || !shipped(text(*modes, "dark")) || !shipped(text(*modes, "light"))) {
          return false;
        }
      } else if (input.empty()) {
        return false;
      }

      auto& entry = review.entries.emplace_back();
      entry.id = id;
      if (table.contains(kGtkExtension)) {
        const auto toolkit = text(table, kGtkExtension);
        if (!isGtkToolkit(toolkit) || !safeTemplateId(id) || !input.ends_with(".css")) {
          return false;
        }
        for (const auto* field : {"output_path", "requires_path", "reload"}) {
          if (table.contains(field)) {
            return false;
          }
        }
        entry.builtinTemplate = kGtkTemplate;
        entry.outputs.push_back(gtkExtensionPath(toolkit, app, id));
        return true;
      }

      if (const auto* paths = table["output_path"].as_array()) {
        if (paths->empty()) {
          return false;
        }
        for (const auto& path : *paths) {
          entry.outputs.emplace_back(path.value_or(std::string_view{}));
        }
      } else if (table.contains("output_path")) {
        entry.outputs.emplace_back(text(table, "output_path"));
      }
      if (entry.outputs.empty() || !std::ranges::all_of(entry.outputs, nonempty)) {
        return false;
      }
      entry.requiresPath = text(table, "requires_path");
      return true;
    }
    // Bind permission to the exact process, signal and argument boundaries, not the downloaded revision.
    bool reviewReloads(const toml::table& entries, std::string_view id, ipc::community::TemplateReview& review) {
      nlohmann::json actions = nlohmann::json::object();
      for (const auto& [name, node] : entries) {
        const auto* table = node.as_table();
        if (!table || !validFields(*table)) {
          return false;
        }
        const auto* reload = table->get("reload");
        if (!reload) {
          continue;
        }
        const auto parsed = parseTemplateReload(*reload);
        if (!parsed || table->contains(kGtkExtension)) {
          return false;
        }
        if (!(*table)["enabled"].value_or(true)) {
          continue;
        }
        auto& action = actions[name.str()];
        if (!parsed->process.empty()) {
          action["process"] = parsed->process;
        }
        if (!parsed->signal.empty()) {
          action["signal"] = parsed->signal;
        } else {
          action["command"] = parsed->command;
        }
      }
      if (!actions.empty()) {
        review.reloadApproval = std::string(id) + ":" + actions.dump();
        for (auto& entry : review.entries) {
          if (auto it = actions.find(entry.id); it != actions.end()) {
            entry.reload = it->dump();
          }
        }
      }
      return true;
    }
  } // namespace

  bool prepareCommunityTemplate(toml::table& root, std::string_view id, const std::vector<std::string>& approvals) {
    auto* entries = root["templates"].as_table();
    ipc::community::TemplateReview review;
    if (!entries || !reviewReloads(*entries, id, review)) {
      return false;
    }
    if (!std::ranges::contains(approvals, review.reloadApproval)) {
      for (auto&& [key, node] : *entries) {
        node.as_table()->erase("reload");
      }
    }
    return true;
  }

  bool safeTemplateId(std::string_view id) {
    return !id.empty()
        && id.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")
        == std::string_view::npos;
  }

  std::vector<CommunityApp> parseCommunityTemplates(std::string_view json) {
    const auto root = nlohmann::json::parse(json, nullptr, false);
    if (!root.is_array()) {
      return {};
    }
    std::unordered_map<std::string_view, unsigned> counts;
    for (const auto& entry : root) {
      ++counts[field(entry, "name")];
    }
    std::vector<CommunityApp> apps;
    apps.reserve(root.size());
    static constexpr std::string_view categories[] = {"ai",         "audio",    "browser", "chat",
                                                      "compositor", "editor",   "gaming",  "launcher",
                                                      "system",     "terminal", "misc"};
    for (std::size_t i = 0; i < root.size(); ++i) {
      const auto& entry = root[i];
      const auto id = field(entry, "name");
      CommunityApp app;
      app.id = id;
      app.category = field(entry, "category");
      if (!safeTemplateId(id)
          || counts[id] != 1
          || !std::ranges::contains(categories, app.category)
          || !readFiles(entry, app)) {
        kLog.warn("Ignoring invalid community template at catalog index {}", i);
        continue;
      }
      apps.push_back(std::move(app));
    }
    return apps;
  }

  std::string communityInventory(const CommunityApp& app) {
    nlohmann::json files = nlohmann::json::array();
    for (const auto& file : app.files) {
      files.push_back({{"name", file.name}, {"md5", file.md5}, {"mode", "0600"}});
    }
    nlohmann::json inventory = nlohmann::json::array();
    inventory.push_back({{"name", app.id}, {"category", app.category}, {"files", std::move(files)}});
    return inventory.dump();
  }

  std::string communityFileUrl(std::string_view id, std::string_view name) {
    if (!safeTemplateId(id) || !safeFileName(name)) {
      return {};
    }
    auto url = std::format("{}/templates", kApiUrl);
    url += '/' + StringUtils::urlEncode(id);
    for (auto part : name | std::views::split('/')) {
      url += '/' + StringUtils::urlEncode(std::string_view(part));
    }
    return url;
  }

  ipc::community::TemplateReview reviewCommunityTemplate(const CommunityApp& app, std::string_view manifest) {
    toml::table root;
    try {
      root = toml::parse(manifest);
    } catch (const toml::parse_error&) {
      return {};
    }
    const auto* catalog = root["catalog"].as_table();
    const auto* info = root["catalog"][app.id].as_table();
    const auto* entries = root["templates"].as_table();
    if (root.size() != 2
        || !safeTemplateId(app.id)
        || !catalog
        || catalog->size() != 1
        || !info
        || info->size() != 2
        || !entries
        || !nonempty(text(*info, "name"))
        || text(*info, "category") != app.category) {
      return {};
    }
    ipc::community::TemplateReview review;
    review.name = text(*info, "name");
    review.files.reserve(app.files.size());
    for (const auto& file : app.files) {
      review.files.push_back(file.name);
    }
    for (auto&& [key, node] : *entries) {
      const auto* table = node.as_table();
      if (!table) {
        return {};
      }
      if (const auto* enabled = table->get_as<bool>("enabled"); enabled && !enabled->get()) {
        continue;
      }
      if (!readEntry(*table, review, app.id, key.str())) {
        return {};
      }
    }
    if (review.entries.empty() || !reviewReloads(*entries, app.id, review)) {
      return {};
    }
    std::ranges::stable_sort(review.entries, {}, [&](const auto& entry) {
      return (*entries)[entry.id]["index"].value_or(0);
    });
    review.state = ipc::community::State::Ready;
    return review;
  }
} // namespace pollen::desktop::theme
