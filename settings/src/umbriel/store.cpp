#include "umbriel/store.h"

#include "umbriel/document.h"
#include "umbriel/values.h"
#include "util/file_utils.h"
#include "util/string_utils.h"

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

    Result loadDocument(SettingsRegistry& registry, const toml::table& document, const toml::table* active = nullptr) {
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
        auto inherited = state.inherited;
        if (active) {
          auto running = readValue(*active, field.id, field);
          // A running compositor can expose values beyond the editor's range. Never copy them into the file.
          inherited = running && *running && displayValue(field, **running) ? *running : std::nullopt;
          if (inherited == *value) {
            inherited.reset();
          }
        }
        if (!registry.load(field.id, std::move(inherited), std::move(*value))) {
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

    Result writeEdits(const toml::table& saved, const toml::table& next, std::string_view socket) {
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
      auto active = readActive(socket, *document, &next);
      if (!active) {
        return std::unexpected(active.error());
      }
      if (auto result = merge(*document, saved, next); !result) {
        return result;
      }
      // Concurrent writers can add equivalent chords under different TOML keys. Check the combined file.
      SettingsRegistry current;
      if (auto result = loadDocument(current, *document, &*active); !result) {
        return result;
      }
      BindingStore bindings;
      const auto& modKey = std::get<std::string>(current.find("general.mod_key")->displayed);
      if (auto result = readBindings(bindings, *document, *active, modKey); !result) {
        return result;
      }
      Collections collections;
      if (auto result = readCollections(collections, *document, *active); !result) {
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

  Result Store::load(Model& model, std::string socket) {
    const auto path = settingsPath();
    if (!path.is_absolute()) {
      return std::unexpected("No absolute configuration directory");
    }
    auto document = readDocument(path);
    if (!document) {
      return std::unexpected(document.error());
    }
    auto active = readActive(socket, *document);
    if (!active) {
      return std::unexpected(active.error());
    }
    auto candidate = model;
    candidate.registry.discard(Owner::Compositor);
    if (auto result = loadDocument(candidate.registry, *document, socket.empty() ? nullptr : &*active); !result) {
      return result;
    }
    if (auto result = readBindings(
            candidate.bindings, *document, *active, std::get<std::string>(candidate.get("general.mod_key"))
        );
        !result) {
      return result;
    }
    if (auto result = readCollections(candidate.collections, *document, *active); !result) {
      return result;
    }
    if (auto result = readOutputs(candidate, *document, *active); !result) {
      return result;
    }
    candidate.updateMotion();
    model = std::move(candidate);
    m_saved = std::move(*document);
    m_socket = std::move(socket);
    return {};
  }

  Result Store::save(Model& model) {
    auto next = m_saved;
    writeBindings(model.bindings, next);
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
          if (auto result = writeEdits(m_saved, next, m_socket); !result) {
            return result;
          }
          m_saved = std::move(next);
          for (auto& [page, group] : model.collections) {
            std::size_t index = 0;
            for (auto& record : group.entries) {
              if (!record.inherited && (!record.fields.empty() || record.source)) {
                record.source = index++;
              }
            }
          }
          return {};
        },
        next != m_saved
    );
  }
} // namespace pollen::umbriel
