#include "umbriel_settings.h"

#include "catalog.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <glib/gstdio.h>
#include <sstream>
#include <sys/file.h>
#include <sys/stat.h>
#include <toml++/toml.hpp>
#include <utility>

namespace pollen {
  namespace {
    using Result = SettingsRegistry::SaveResult;
    namespace fs = std::filesystem;

    fs::path settingsPath() { return FileUtils::expandXdgBaseDir("$XDG_CONFIG_HOME/umbriel/settings.toml"); }

    std::expected<toml::table, std::string> readDocument(const fs::path& path) {
      struct stat info{};
      if (lstat(path.c_str(), &info) != 0) {
        if (errno == ENOENT) {
          return toml::table{};
        }
        return std::unexpected(std::format("{}: {}", path.string(), g_strerror(errno)));
      }
      if (!S_ISREG(info.st_mode) || info.st_nlink != 1) {
        return std::unexpected(std::format("Expected a regular file with no other links at {}", path.string()));
      }
      g_autofree char* text = nullptr;
      g_autoptr(GError) error = nullptr;
      gsize length = 0;
      if (!g_file_get_contents(path.c_str(), &text, &length, &error)) {
        return std::unexpected(error->message);
      }
      try {
        return toml::parse(std::string_view(text, length), path.string());
      } catch (const toml::parse_error& e) {
        return std::unexpected(std::format("{}:{}: {}", path.string(), e.source().begin.line, e.description()));
      }
    }

    std::expected<std::optional<Scalar>, std::string> readScalar(const toml::table& document, const Setting& field) {
      const toml::node* node = &document;
      for (auto part : StringUtils::split(field.id, '.')) {
        if (!node->is_table()) {
          return std::unexpected("Expected a table above " + field.id);
        }
        node = node->as_table()->get(part);
        if (!node) {
          return std::nullopt;
        }
      }
      if (const auto* flag = node->as_boolean()) {
        return flag->get();
      }
      if (const auto* token = node->as_string()) {
        return token->get();
      }
      if (std::holds_alternative<Percentage>(*field.binding)) {
        if (const auto number = node->value<double>()) {
          return *number;
        }
      } else if (const auto* number = node->as_integer(); number && std::in_range<int>(number->get())) {
        return static_cast<int>(number->get());
      }
      return std::unexpected("Invalid value for " + field.id);
    }

    Result loadDocument(SettingsRegistry& registry, const toml::table& document) {
      for (const auto& field : settings()) {
        if (field.owner != Owner::Compositor || !field.binding) {
          continue;
        }
        const auto& state = *registry.find(field.id);
        if (state.pending()) {
          return std::unexpected("Unsaved changes to " + field.id);
        }
        auto value = readScalar(document, field);
        if (!value) {
          return std::unexpected(value.error());
        }
        if (!registry.load(field.id, state.inherited, std::move(*value))) {
          return std::unexpected("Invalid value for " + field.id);
        }
      }
      return {};
    }

    // loadDocument has checked that each existing parent is a table.
    void patch(toml::table& table, std::string_view path, const std::optional<Scalar>& value) {
      const auto dot = path.find('.');
      if (dot == std::string_view::npos) {
        if (value) {
          std::visit([&](const auto& v) { table.insert_or_assign(path, v); }, *value);
        } else {
          table.erase(path);
        }
        return;
      }
      const auto key = path.substr(0, dot);
      const auto it = table.insert(key, toml::table{}).first;
      auto& child = *it->second.as_table();
      patch(child, path.substr(dot + 1), value);
      if (child.empty()) {
        table.erase(it);
      }
    }

    Result writeEdits(const SettingsRegistry& registry, const SettingsRegistry::Edits& edits) {
      const auto path = settingsPath();
      const auto dir = path.parent_path();
      if (!path.is_absolute()) {
        return std::unexpected("No absolute configuration directory");
      }
      if (g_mkdir_with_parents(dir.c_str(), 0700) != 0) {
        return std::unexpected(std::format("{}: {}", dir.string(), g_strerror(errno)));
      }
      // Replacing the file also replaces its inode. Lock the parent for the whole read-modify-write.
      g_autofd int lock = open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
      if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) {
        return std::unexpected(std::format("{}: {}", dir.string(), g_strerror(errno)));
      }
      auto document = readDocument(path);
      if (!document) {
        return std::unexpected(document.error());
      }
      SettingsRegistry current;
      if (auto result = loadDocument(current, *document); !result) {
        return result;
      }
      bool changed = false;
      for (const auto& [id, value] : edits) {
        const auto& stored = current.find(id)->savedOverride;
        if (stored == value) {
          continue;
        }
        if (stored != registry.find(id)->savedOverride) {
          return std::unexpected("Another change was saved for " + id);
        }
        patch(*document, id, value);
        changed = true;
      }
      if (!changed) {
        return {};
      }
      std::ostringstream stream;
      if (!(stream << *document << '\n')) {
        return std::unexpected("Unable to serialize Umbriel settings");
      }
      const auto text = stream.view();
      g_autoptr(GError) error = nullptr;
      if (!g_file_set_contents_full(
              path.c_str(), text.data(), static_cast<gssize>(text.size()), G_FILE_SET_CONTENTS_CONSISTENT, 0600, &error
          )) {
        return std::unexpected(error->message);
      }
      return {};
    }
  } // namespace

  SettingsRegistry::SaveResult loadUmbrielSettings(SettingsRegistry& registry) {
    const auto path = settingsPath();
    if (!path.is_absolute()) {
      return std::unexpected("No absolute configuration directory");
    }
    auto document = readDocument(path);
    if (!document) {
      return std::unexpected(document.error());
    }
    auto candidate = registry;
    if (auto result = loadDocument(candidate, *document); !result) {
      return result;
    }
    registry = std::move(candidate);
    return {};
  }

  SettingsRegistry::SaveResult saveUmbrielSettings(SettingsRegistry& registry) {
    return registry.save(Owner::Compositor, [&](const auto& edits) { return writeEdits(registry, edits); });
  }
} // namespace pollen
