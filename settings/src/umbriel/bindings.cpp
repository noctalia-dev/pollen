#include "umbriel/document.h"
#include "util/string_utils.h"

namespace pollen::umbriel {
  namespace {
    template <typename T> bool option(const toml::table& table, std::string_view key, T& target) {
      if (!table.contains(key)) {
        return true;
      }
      const auto value = table[key].value<T>();
      if (!value) {
        return false;
      }
      target = *value;
      return true;
    }

    bool readOptions(const toml::table& options, Binding& b) {
      return option(options, "action", b.action)
          && option(options, "release", b.release)
          && option(options, "submap", b.nextSubmap)
          && option(options, "repeat", b.repeat)
          && option(options, "allow_when_locked", b.allowLocked)
          && option(options, "allow_when_inhibited", b.allowInhibited)
          && option(options, "cooldown_ms", b.cooldownMs);
    }

    std::optional<Binding> decode(std::string_view chord, const toml::node& node, const toml::table* base = nullptr) {
      Binding b;
      if (chord.starts_with("submap[")) {
        auto end = chord.find(']');
        if (end == std::string_view::npos || end == 7) {
          return {};
        }
        b.context = chord.substr(7, end - 7);
        chord = StringUtils::trimView(chord.substr(end + 1));
        if (chord.starts_with(',')) {
          chord.remove_prefix(1);
        }
      }
      b.trigger = StringUtils::trimView(chord);
      if (const auto* action = node.as_string()) {
        b.action = action->get();
      } else if (const auto* options = node.as_table()) {
        // Umbriel deep-merges tables, while a string replaces the entire shortcut.
        if ((base && !readOptions(*base, b)) || !readOptions(*options, b)) {
          return {};
        }
      } else {
        return {};
      }
      return b;
    }
  } // namespace

  Result readBindings(
      BindingStore& bindings, const toml::table& document, const toml::table& packaged, std::string_view modifier
  ) {
    bindings = {};
    bindings.setModifier(std::string(modifier));
    const auto* local = document["keybinds"].as_table();
    const auto* defaults = packaged["keybinds"].as_table();
    if ((!local && document.contains("keybinds")) || (!defaults && packaged.contains("keybinds"))) {
      return std::unexpected("Expected [keybinds]");
    }
    if (local) {
      for (const auto& [key, node] : *local) {
        auto binding = decode(key.str(), node, packaged["keybinds"][key].as_table());
        if (!binding || !bindings.save(*binding)) {
          return std::unexpected("Invalid shortcut: " + std::string(key.str()));
        }
      }
    }
    if (defaults) {
      std::vector<DefaultBinding> inherited;
      for (const auto& [key, node] : *defaults) {
        auto binding = decode(key.str(), node);
        if (!binding) {
          return std::unexpected("Invalid Umbriel shortcut: " + std::string(key.str()));
        }
        // Only an identical TOML key replaces a key from an earlier file. Reordered modifiers collide.
        if (local && !local->contains(key.str())) {
          const auto trigger = canonicalTrigger(binding->trigger, modifier);
          for (const auto& saved : bindings.local()) {
            if (saved.context == binding->context && canonicalTrigger(saved.trigger, modifier) == trigger) {
              return std::unexpected("Duplicate shortcut: " + saved.trigger);
            }
          }
        }
        inherited.push_back({std::move(*binding), node.is_table() && node.as_table()->contains("action")});
      }
      bindings.setDefaults(std::move(inherited));
    }
    return {};
  }

  void writeBindings(const BindingStore& bindings, toml::table& document, const toml::table& packaged) {
    toml::table result;
    for (const auto& b : bindings.local()) {
      const auto key = b.context.empty() ? b.trigger : "submap[" + b.context + "]," + b.trigger;
      auto previous = document["keybinds"][key];
      const auto base = packaged["keybinds"][key];
      if (previous && decode(key, *previous.node(), base.as_table()) == b) {
        result.insert(key, *previous.node());
        continue;
      }
      toml::table options;
      if (auto* saved = previous.as_table()) {
        options = *saved;
      }
      for (const auto* name :
           {"action", "release", "submap", "repeat", "allow_when_locked", "allow_when_inhibited", "cooldown_ms"}) {
        options.erase(name);
      }
      if (!b.release.empty()) {
        options.insert("release", b.release);
      }
      if (!b.nextSubmap.empty()) {
        options.insert("submap", b.nextSubmap);
      }
      // Explicitly turn off options that would otherwise survive the table merge.
      if (!b.repeat || base["repeat"] == false) {
        options.insert("repeat", b.repeat);
      }
      if (b.allowLocked || base["allow_when_locked"] == true) {
        options.insert("allow_when_locked", b.allowLocked);
      }
      if (b.allowInhibited || base["allow_when_inhibited"] == true) {
        options.insert("allow_when_inhibited", b.allowInhibited);
      }
      if (b.cooldownMs || base["cooldown_ms"]) {
        options.insert("cooldown_ms", b.cooldownMs);
      }
      if (options.empty()) {
        result.insert(key, b.action);
      } else {
        if (!b.action.empty()) {
          options.insert("action", b.action);
        }
        options.is_inline(true);
        result.insert(key, std::move(options));
      }
    }
    if (!result.empty()) {
      document.insert_or_assign("keybinds", std::move(result));
    } else if (auto* table = document["keybinds"].as_table(); table && !table->empty()) {
      document.erase("keybinds");
    }
  }
} // namespace pollen::umbriel
