#include "config/override_table.h"

#include "config/schema/config_schema.h"
#include "config/schema/engine.h"
#include "core/input/key_chord.h"

#include <algorithm>
#include <type_traits>

namespace pollen::desktop::config {
  namespace notify = pollen::desktop::ipc::notifications;

  namespace {

    void pruneEmptyOverrideTables(
        toml::table& root, const std::vector<std::string>& changedPath, std::size_t preserveDepth = 0
    ) {
      if (changedPath.size() < 2) {
        return;
      }

      for (std::size_t depth = changedPath.size() - 1; depth > 0; --depth) {
        if (preserveDepth > 0 && depth <= preserveDepth) {
          break;
        }

        toml::table* parent = &root;
        for (std::size_t i = 0; i + 1 < depth; ++i) {
          parent = parent->get_as<toml::table>(changedPath[i]);
          if (parent == nullptr) {
            return;
          }
        }

        auto* node = parent->get(changedPath[depth - 1]);
        auto* table = node != nullptr ? node->as_table() : nullptr;
        if (table == nullptr || !table->empty()) {
          break;
        }
        parent->erase(changedPath[depth - 1]);
      }
    }

  } // namespace

  std::string overridePathKey(const std::vector<std::string>& path) {
    std::string key;
    for (const auto& part : path) {
      if (!key.empty()) {
        key.push_back('.');
      }
      key += part;
    }
    return key;
  }

  namespace {

    template <class Layout>
    Layout readLayout(const toml::table& root, std::string_view key, const schema::Schema<Layout>& fields) {
      Layout layout;
      if (const auto* section = root[key].as_table()) {
        schema::Diagnostics diagnostics;
        schema::readInto(*section, layout, fields, key, diagnostics);
      }
      return layout;
    }

    bool sameValue(const toml::table& a, const toml::table& b, std::string_view key) {
      const auto left = a[key];
      const auto right = b[key];
      if (left.is_number() && right.is_number() && left.type() != right.type()) {
        return left.value<double>() == right.value<double>();
      }
      return left == right;
    }

    void
    applyEdits(toml::table& overrides, const toml::table* base, const toml::table& original, const toml::table& draft) {
      for (const auto& [key, node] : original) {
        if (!draft.contains(key)) {
          overrides.erase(key);
        }
      }
      for (const auto& [key, node] : draft) {
        if (sameValue(original, draft, key.str())) {
          continue;
        }
        const auto* before = original.get_as<toml::table>(key);
        const auto* after = node.as_table();
        if (before && after && !after->empty()) {
          auto* changes = ensureTable(overrides, key.str());
          applyEdits(*changes, base ? base->get_as<toml::table>(key) : nullptr, *before, *after);
          if (changes->empty()) {
            overrides.erase(key);
          }
        } else if (base && sameValue(*base, draft, key.str())) {
          overrides.erase(key);
        } else {
          overrides.insert_or_assign(key, node);
        }
      }
    }

  } // namespace

  DesktopWidgetsConfig readDesktopWidgets(const toml::table& root) {
    return readLayout(root, "desktop_widgets", schema::desktopWidgetsSchema());
  }

  ControlCenterConfig readControlCenter(const toml::table& root) {
    return readLayout(root, "control_center", schema::controlCenterSchema());
  }

  bool applyHomeEdits(
      toml::table& overrides, const ControlCenterConfig& base, const ControlCenterConfig& current,
      const HomeLayoutEdits& edits
  ) {
    // A move can change both columns. Check the pair before writing either one (desktop_widgets_config_test).
    if (current.homeLeft != edits.original.homeLeft || current.homeRight != edits.original.homeRight) {
      return false;
    }
    const auto patch = [&](const char* key, auto member) {
      const auto& value = edits.draft.*member;
      if (value == edits.original.*member) {
        return;
      }
      if (value == base.*member) {
        eraseOverridePath(overrides, {"control_center", key});
      } else {
        insertOverrideValue(*ensureTable(overrides, "control_center"), key, value);
      }
    };
    patch(ipc::control_center::kHomeLeft, &ControlCenterConfig::homeLeft);
    patch(ipc::control_center::kHomeRight, &ControlCenterConfig::homeRight);
    return true;
  }

  void applyDesktopWidgetEdits(
      toml::table& overrides, const DesktopWidgetsConfig& base, const DesktopWidgetsConfig& original,
      const DesktopWidgetsConfig& draft
  ) {
    const auto& fields = schema::desktopWidgetsSchema();
    const auto file = schema::writeTable(base, fields);
    auto before = schema::writeTable(original, fields);
    auto after = schema::writeTable(draft, fields);
    before.erase("enabled");
    after.erase("enabled");
    auto* changes = ensureTable(overrides, "desktop_widgets");
    applyEdits(*changes, &file, before, after);
    if (changes->empty()) {
      overrides.erase("desktop_widgets");
    }
  }

  void insertOverrideValue(toml::table& table, std::string_view key, const ConfigOverrideValue& value) {
    std::visit(
        [&](const auto& concrete) {
          using T = std::decay_t<decltype(concrete)>;
          if constexpr (std::is_same_v<T, std::vector<std::string>>) {
            toml::array array;
            for (const auto& item : concrete) {
              array.push_back(item);
            }
            table.insert_or_assign(key, std::move(array));
          } else if constexpr (std::is_same_v<T, std::vector<SessionPanelActionConfig>>) {
            toml::array array;
            for (const auto& item : concrete) {
              if (item.action.empty()) {
                continue;
              }
              toml::table row;
              row.insert_or_assign("action", item.action);
              row.insert_or_assign("enabled", item.enabled);
              if (item.command.has_value() && !item.command->empty()) {
                row.insert_or_assign("command", *item.command);
              }
              if (item.label.has_value() && !item.label->empty()) {
                row.insert_or_assign("label", *item.label);
              }
              if (item.glyph.has_value() && !item.glyph->empty()) {
                row.insert_or_assign("glyph", *item.glyph);
              }
              row.insert_or_assign("variant", std::string(enumToKey(kSessionActionButtonVariants, item.variant)));
              if (item.shortcut.has_value()) {
                row.insert_or_assign("shortcut", keyChordToString(*item.shortcut));
              }
              row.insert_or_assign("countdown_seconds", item.countdownSeconds);
              array.push_back(std::move(row));
            }
            table.insert_or_assign(key, std::move(array));
          } else if constexpr (std::is_same_v<T, std::vector<BarGroup>>) {
            toml::array array;
            for (const auto& item : concrete) {
              if (item.id.empty()) {
                continue;
              }
              array.push_back(schema::writeTable(item, schema::barGroupSchema()));
            }
            table.insert_or_assign(key, std::move(array));
          } else if constexpr (std::is_same_v<T, std::vector<IdleBehaviorConfig>>) {
            toml::table behaviorTable;
            toml::array behaviorOrder;
            for (const auto& item : concrete) {
              if (item.name.empty()) {
                continue;
              }
              toml::table row;
              row.insert_or_assign("enabled", item.enabled);
              row.insert_or_assign("timeout", item.timeoutSeconds);
              if (item.lockedTimeoutSeconds > 0.0) {
                row.insert_or_assign("locked_timeout", item.lockedTimeoutSeconds);
              }
              if (!item.action.empty()) {
                row.insert_or_assign("action", item.action);
              }
              if (!item.command.empty()) {
                row.insert_or_assign("command", item.command);
              }
              if (!item.resumeCommand.empty()) {
                row.insert_or_assign("resume_command", item.resumeCommand);
              }
              if (item.action == "suspend" && !item.lockBeforeSuspend) {
                row.insert_or_assign("lock_before_suspend", false);
              }
              behaviorTable.insert_or_assign(item.name, std::move(row));
              behaviorOrder.push_back(item.name);
            }
            table.insert_or_assign(key, std::move(behaviorTable));
            // Preserve user-defined behavior list order (table iteration order is not
            // a reliable ordering source after round-trips).
            if (key == "behavior") {
              table.insert_or_assign("behavior_order", std::move(behaviorOrder));
            }
          } else if constexpr (std::is_same_v<T, std::vector<NotificationFilterConfig>>) {
            toml::table filterTable;
            toml::array filterOrder;
            for (const auto& item : concrete) {
              if (item.name.empty()) {
                continue;
              }
              toml::table row;
              row.insert_or_assign(notify::kEnabled, item.enabled);
              if (!item.match.empty()) {
                row.insert_or_assign(notify::kMatch, item.match);
              }
              if (!item.matchContent.empty()) {
                row.insert_or_assign(notify::kMatchContent, item.matchContent);
              }
              row.insert_or_assign(notify::kShowToast, item.showToast);
              row.insert_or_assign(notify::kSaveHistory, item.saveHistory);
              row.insert_or_assign(notify::kPlaySound, item.playSound);
              row.insert_or_assign(notify::kBypassDnd, item.bypassDnd);
              row.insert_or_assign(notify::kAllowPermanent, item.allowPermanent);
              if (item.overrideDuration.has_value()) {
                row.insert_or_assign(notify::kOverrideDuration, static_cast<std::int64_t>(*item.overrideDuration));
              }
              if (!item.allowedUrgencies.empty()) {
                toml::array urgencies;
                for (const auto& urgency : item.allowedUrgencies) {
                  urgencies.push_back(urgency);
                }
                row.insert_or_assign(notify::kAllowedUrgencies, std::move(urgencies));
              }
              filterTable.insert_or_assign(item.name, std::move(row));
              filterOrder.push_back(item.name);
            }
            table.insert_or_assign(key, std::move(filterTable));
            if (key == notify::kFilter) {
              table.insert_or_assign(notify::kFilterOrder, std::move(filterOrder));
            }
          } else if constexpr (std::is_same_v<T, std::vector<KeyChord>>) {
            toml::array array;
            for (const auto& item : concrete) {
              std::string serialized = keyChordToString(item);
              if (serialized.empty()) {
                continue;
              }
              array.push_back(std::move(serialized));
            }
            table.insert_or_assign(key, std::move(array));
          } else {
            table.insert_or_assign(key, concrete);
          }
        },
        value
    );
  }

  const toml::node* findOverrideNode(const toml::table& root, const std::vector<std::string>& path) {
    const toml::table* table = &root;
    for (std::size_t i = 0; i < path.size(); ++i) {
      if (i + 1 == path.size()) {
        return table->get(path[i]);
      }
      const auto* next = table->get_as<toml::table>(path[i]);
      if (next == nullptr) {
        return nullptr;
      }
      table = next;
    }
    return nullptr;
  }

  bool eraseOverridePath(toml::table& root, const std::vector<std::string>& path, std::size_t preserveDepth) {
    if (path.empty()) {
      return false;
    }

    toml::table* table = &root;
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
      auto* next = table->get_as<toml::table>(path[i]);
      if (next == nullptr) {
        return false;
      }
      table = next;
    }

    if (table->erase(path.back()) == 0) {
      return false;
    }
    pruneEmptyOverrideTables(root, path, preserveDepth);
    return true;
  }

} // namespace pollen::desktop::config
