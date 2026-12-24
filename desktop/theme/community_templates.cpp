#include "theme/community_templates.h"

#include "config/toml.h"
#include "core/log.h"
#include "net/api.h"
#include "theme/gtk_extensions.h"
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
            || mode.find_first_not_of("01234567") != std::string_view::npos) {
          return false;
        }
        app.files.push_back({std::string(name), StringUtils::toLower(md5), ((mode[1] - '0') & 1) != 0});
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

    bool validCommand(std::string_view command, const std::vector<std::string>& files) {
      while (true) {
        const auto start = command.find("{{");
        if (start == std::string_view::npos) {
          return true;
        }
        command.remove_prefix(start + 2);
        const auto end = command.find("}}");
        if (end == std::string_view::npos) {
          return false;
        }
        const auto expr = StringUtils::trimView(command.substr(0, end));
        command.remove_prefix(end + 2);
        if (expr == "config_dir" && command.starts_with('/')) {
          command.remove_prefix(1);
          const auto name = command.substr(0, command.find_first_of("'\" \t\n\r;|&<>"));
          if (!std::ranges::contains(files, name)) {
            return false;
          }
        }
      }
    }

    bool validFields(const toml::table& table, const std::vector<std::string>& files) {
      for (auto&& [key, value] : table) {
        const auto fieldName = key.str();
        if (fieldName == "enabled" || fieldName == "hook_async") {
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
        } else if (fieldName == "input_path_modes" || fieldName == "output_path") {
          continue;
        } else if (
            fieldName == "pre_hook"
            || fieldName == "post_hook"
            || fieldName == "undo_hook"
            || fieldName == "input_path_dynamic"
            || fieldName == "output_path_dynamic"
        ) {
          const auto command = text(table, fieldName);
          if (fieldName.ends_with("_hook") && value.is_string() && command.empty()) {
            continue;
          }
          if (!nonempty(command) || !validCommand(command, files)) {
            return false;
          }
        } else if (
            fieldName == "requires_path"
            || fieldName == "compare_to"
            || fieldName == "input_path"
            || fieldName == "post_action"
            || fieldName == kGtkExtension
        ) {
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
      if (!nonempty(id) || !validFields(table, review.files)) {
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
      } else if (input.empty() && !table.contains("input_path_dynamic")) {
        return false;
      }

      auto& entry = review.entries.emplace_back();
      entry.id = id;
      if (table.contains(kGtkExtension)) {
        const auto toolkit = text(table, kGtkExtension);
        if (!isGtkTemplate(toolkit) || !safeTemplateId(id) || !input.ends_with(".css")) {
          return false;
        }
        for (auto field :
             {"output_path", "output_path_dynamic", "pre_hook", "post_hook", "undo_hook", "post_action",
              "requires_path", "hook_async"}) {
          if (table.contains(field)) {
            return false;
          }
        }
        entry.builtinTemplate = toolkit;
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
      if (!std::ranges::all_of(entry.outputs, nonempty)
          || (entry.outputs.empty() && !table.contains("output_path_dynamic"))) {
        return false;
      }
      if (table.contains("post_action")) {
        if (text(table, "post_action") != ipc::community::kFirefoxTheme || entry.outputs.size() != 1) {
          return false;
        }
        review.unsupported = ipc::community::kFirefoxTheme;
      }
      entry.requiresPath = text(table, "requires_path");
      entry.inputPathDynamic = text(table, "input_path_dynamic");
      entry.outputPathDynamic = text(table, "output_path_dynamic");
      entry.preHook = text(table, "pre_hook");
      entry.postHook = text(table, "post_hook");
      entry.undoHook = text(table, "undo_hook");
      return true;
    }
  } // namespace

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
      files.push_back({{"name", file.name}, {"md5", file.md5}, {"mode", file.executable ? "0700" : "0600"}});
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
    if (review.entries.empty()) {
      return {};
    }
    std::ranges::stable_sort(review.entries, {}, [&](const auto& entry) {
      return (*entries)[entry.id]["index"].value_or(0);
    });
    review.state = ipc::community::State::Ready;
    return review;
  }
} // namespace pollen::desktop::theme
