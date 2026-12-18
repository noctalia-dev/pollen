#include "backends/umbriel/document.h"
#include "util/string_utils.h"

#include <limits>

namespace pollen::umbriel {
  namespace {
    std::string chordKey(const Binding& binding) {
      return binding.context.empty() ? binding.trigger : "submap[" + binding.context + "]," + binding.trigger;
    }

    std::optional<Binding> decode(std::string_view chord, const Json& node, const Json& base) {
      Binding b;
      if (chord.starts_with("submap[")) {
        const auto end = chord.find(']');
        if (end == chord.npos || end == 7) {
          return {};
        }
        b.context = chord.substr(7, end - 7);
        chord = StringUtils::trimView(chord.substr(end + 1));
        if (chord.starts_with(',')) {
          chord.remove_prefix(1);
        }
      }
      b.trigger = StringUtils::trimView(chord);
      if (node.is_string()) {
        b.action = node.get<std::string>();
      } else if (node.is_object()) {
        auto options = base.is_object() ? base : Json::object();
        options.update(node);
        b.action = options.value("action", "");
        b.release = options.value("release", "");
        b.nextSubmap = options.value("submap", "");
        b.repeat = options.value("repeat", true);
        b.allowLocked = options.value("allow_when_locked", false);
        b.allowInhibited = options.value("allow_when_inhibited", false);
        if (const auto& cooldown = lookup(options, "cooldown_ms"); !cooldown.is_null()) {
          if (!cooldown.is_number_integer() || cooldown < 0 || cooldown > std::numeric_limits<int>::max()) {
            return {};
          }
          b.cooldownMs = cooldown.get<int>();
        }
      } else {
        return {};
      }
      return b;
    }
  } // namespace

  Result readBindings(BindingStore& bindings, const Json& document, const Json& base, std::string_view modifier) {
    std::vector<Binding> saved;
    std::vector<DefaultBinding> inherited;
    const auto& local = lookup(document, "keybinds");
    const auto& defaults = lookup(base, "keybinds");
    if ((!local.is_null() && !local.is_object()) || (!defaults.is_null() && !defaults.is_object())) {
      return std::unexpected("Expected a keybind table");
    }
    for (const auto& [key, node] : defaults.items()) {
      auto binding = decode(key, node, nullptr);
      if (!binding) {
        return std::unexpected("Invalid Umbriel shortcut: " + key);
      }
      if (binding->action != "unbind") {
        inherited.push_back({std::move(*binding), node.contains("action")});
      }
    }
    for (const auto& [key, node] : local.items()) {
      auto binding = decode(key, node, lookup(defaults, key));
      if (!binding) {
        return std::unexpected("Invalid shortcut: " + key);
      }
      saved.push_back(std::move(*binding));
    }
    bindings.load(std::move(saved), std::move(inherited), modifier);
    return {};
  }

  void writeBindings(const BindingStore& bindings, Json& document, const Json& base) {
    auto result = Json::object();
    const auto& saved = lookup(document, "keybinds");
    const auto& defaults = lookup(base, "keybinds");
    // Preserve the spelling of submap keys supplied by the compositor.
    std::map<std::string, std::string> keys;
    for (const auto* layer : {&defaults, &saved}) {
      for (const auto& [key, value] : layer->items()) {
        if (auto b = decode(key, value, lookup(defaults, key))) {
          keys[chordKey(*b)] = key;
        }
      }
    }
    const auto name = [&](const Binding& b) {
      const auto key = chordKey(b);
      return keys.contains(key) ? keys.at(key) : key;
    };
    for (const auto& b : bindings.unbound()) {
      result[name(b)] = "unbind";
    }
    for (const auto& b : bindings.local()) {
      const auto key = name(b);
      const auto& previous = lookup(saved, key);
      const auto& inherited = lookup(defaults, key);
      if (!previous.is_null() && decode(key, previous, inherited) == b) {
        result[key] = previous;
        continue;
      }
      auto options = previous.is_object() ? previous : Json::object();
      for (const auto* field :
           {"action", "release", "submap", "repeat", "allow_when_locked", "allow_when_inhibited", "cooldown_ms"}) {
        options.erase(field);
      }
      if (!b.release.empty()) {
        options["release"] = b.release;
      }
      if (!b.nextSubmap.empty()) {
        options["submap"] = b.nextSubmap;
      }
      if (!b.repeat || lookup(inherited, "repeat") == false) {
        options["repeat"] = b.repeat;
      }
      if (b.allowLocked || lookup(inherited, "allow_when_locked") == true) {
        options["allow_when_locked"] = b.allowLocked;
      }
      if (b.allowInhibited || lookup(inherited, "allow_when_inhibited") == true) {
        options["allow_when_inhibited"] = b.allowInhibited;
      }
      if (b.cooldownMs || inherited.contains("cooldown_ms")) {
        options["cooldown_ms"] = b.cooldownMs;
      }
      if (options.empty()) {
        result[key] = b.action;
      } else {
        if (!b.action.empty()) {
          options["action"] = b.action;
        }
        result[key] = std::move(options);
      }
    }
    if (result.empty()) {
      document.erase("keybinds");
    } else {
      document["keybinds"] = std::move(result);
    }
  }
} // namespace pollen::umbriel
