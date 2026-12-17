#include "umbriel/store.h"

#include "umbriel/document.h"
#include "util/file_utils.h"

#include <cerrno>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <glib/gstdio.h>
#include <set>
#include <sstream>
#include <sys/file.h>
#include <sys/stat.h>
#include <toml++/toml.hpp>
#include <utility>

namespace pollen::umbriel {
  namespace {

    namespace fs = std::filesystem;

    const toml::table& packagedDefaults() {
      static const auto defaults = toml::parse(
#include "generated/umbriel_defaults.inc"
      );
      return defaults;
    }

    fs::path settingsPath() { return FileUtils::expandXdgBaseDir(settingsFile); }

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

    Result loadDocument(SettingsRegistry& registry, const toml::table& document) {
      for (const auto& field : settings()) {
        if (!field.globalOverride()) {
          continue;
        }
        const auto& state = *registry.find(field.id);
        if (state.pending()) {
          return std::unexpected("Unsaved changes to " + field.id);
        }
        auto value = readValue(document, field.id, field);
        if (!value) {
          return std::unexpected(value.error());
        }
        auto defaults = readValue(packagedDefaults(), field.id, field);
        if (!defaults) {
          return std::unexpected(defaults.error());
        }
        if (!registry.load(field.id, std::move(*defaults), std::move(*value))) {
          return std::unexpected("Invalid value for " + field.id);
        }
      }
      return {};
    }

    // Merge independent changes, but treat each binding and each ordered rule list as a unit.
    Result
    merge(toml::table& current, const toml::table& saved, const toml::table& next, const std::string& path = {}) {
      std::set<std::string_view> keys;
      for (const auto& [key, value] : saved) {
        keys.insert(key.str());
      }
      for (const auto& [key, value] : next) {
        keys.insert(key.str());
      }
      for (auto key : keys) {
        auto before = saved[key], after = next[key];
        if (before == after || current[key] == after) {
          continue;
        }
        if (current[key] == before) {
          if (after) {
            current.insert_or_assign(key, *after.node());
          } else {
            current.erase(key);
          }
          continue;
        }
        const auto id = path.empty() ? std::string(key) : path + "." + std::string(key);
        if (path == "keybinds"
            || !current[key].is_table()
            || (before && !before.is_table())
            || (after && !after.is_table())) {
          return std::unexpected("Another change was saved for " + id);
        }
        const toml::table empty;
        auto& table = *current[key].as_table();
        auto result = merge(table, before ? *before.as_table() : empty, after ? *after.as_table() : empty, id);
        if (!result) {
          return result;
        }
        if (table.empty()) {
          current.erase(key);
        }
      }
      return {};
    }

    Result writeEdits(const toml::table& saved, const toml::table& next) {
      const auto path = settingsPath();
      const auto dir = path.parent_path();
      if (!path.is_absolute()) {
        return std::unexpected("No absolute state directory");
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
      if (auto result = merge(*document, saved, next); !result) {
        return result;
      }
      // Concurrent writers can add equivalent chords under different TOML keys. Check the combined file.
      SettingsRegistry current;
      if (auto result = loadDocument(current, *document); !result) {
        return result;
      }
      BindingStore bindings;
      const auto& modKey = std::get<std::string>(current.find("general.mod_key")->displayed);
      if (auto result = readBindings(bindings, *document, packagedDefaults(), modKey); !result) {
        return result;
      }
      Collections collections;
      if (auto result = readCollections(collections, *document, packagedDefaults()); !result) {
        return result;
      }
      if (auto result = current.validate(bindings, collections); !result) {
        return result;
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

  Result Store::load(Model& model) {
    const auto path = settingsPath();
    if (!path.is_absolute()) {
      return std::unexpected("No absolute state directory");
    }
    auto document = readDocument(path);
    if (!document) {
      return std::unexpected(document.error());
    }
    auto candidate = model;
    candidate.registry.discard(Owner::Compositor);
    if (auto result = loadDocument(candidate.registry, *document); !result) {
      return result;
    }
    if (auto result = readBindings(
            candidate.bindings, *document, packagedDefaults(), std::get<std::string>(candidate.get("general.mod_key"))
        );
        !result) {
      return result;
    }
    if (auto result = readCollections(candidate.collections, *document, packagedDefaults()); !result) {
      return result;
    }
    if (auto result = readOutputs(candidate, *document, packagedDefaults()); !result) {
      return result;
    }
    candidate.updateMotion();
    model = std::move(candidate);
    m_saved = std::move(*document);
    return {};
  }

  Result Store::save(Model& model) {
    if (auto result = model.registry.validate(model.bindings, model.collections); !result) {
      return result;
    }
    auto next = m_saved;
    writeBindings(model.bindings, next, packagedDefaults());
    if (auto result = writeCollections(model.collections, next); !result) {
      return result;
    }
    if (auto result = writeOutputs(model, next); !result) {
      return result;
    }
    return model.registry.save(
        Owner::Compositor,
        [&](const auto& edits) -> Result {
          for (const auto& [id, value] : edits) {
            patch(next, id, value);
          }
          if (auto result = writeEdits(m_saved, next); !result) {
            return result;
          }
          m_saved = std::move(next);
          for (auto& [page, group] : model.collections) {
            std::size_t index = 0;
            for (auto& record : group.entries) {
              if (record.persisted()) {
                record.source = index++;
              } else {
                record.source.reset();
              }
            }
          }
          return {};
        },
        next != m_saved
    );
  }
} // namespace pollen::umbriel
