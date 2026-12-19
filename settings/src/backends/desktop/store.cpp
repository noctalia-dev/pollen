#include "backends/desktop/store.h"

#include "catalog/catalog.h"
#include "model/model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>

namespace pollen::desktop {

  namespace {
    struct EnumPair {
      std::string_view ui;
      std::string_view wire;
    };

    constexpr std::array<EnumPair, 3> kThemeModes = {{
        {"Dark", "dark"},
        {"Light", "light"},
        {"Automatic", "auto"},
    }};

    constexpr std::array<EnumPair, 4> kThemeSources = {{
        {"Built-in", "builtin"},
        {"From wallpaper", "wallpaper"},
        {"Community", "community"},
        {"Custom", "custom"},
    }};

    constexpr std::array<EnumPair, 4> kShellThemeModes = {{
        {"Follow apps", "follow"},
        {"Dark", "dark"},
        {"Light", "light"},
        {"Automatic", "auto"},
    }};

    constexpr std::array<EnumPair, 2> kTerminalColors = {{
        {"Palette", "palette"},
        {"Standard", "standard"},
    }};

    constexpr std::array<EnumPair, 6> kWallpaperFillModes = {{
        {"Crop", "crop"},
        {"Fit", "fit"},
        {"Center", "center"},
        {"Stretch", "stretch"},
        {"Repeat", "repeat"},
        {"Span", "span"},
    }};

    constexpr std::array<EnumPair, 2> kWallpaperOrders = {{
        {"Random", "random"},
        {"Alphabetical", "alphabetical"},
    }};

    constexpr std::array<EnumPair, 5> kWallpaperSchemes = {{
        {"Content", "m3-content"},
        {"Tonal spot", "m3-tonal-spot"},
        {"Fruit salad", "m3-fruit-salad"},
        {"Rainbow", "m3-rainbow"},
        {"Monochrome", "m3-monochrome"},
    }};

    constexpr std::array<EnumPair, 4> kScreenshotFormats = {{
        {"PNG", "png"},
        {"JPEG", "jpeg"},
        {"WebP", "webp"},
        {"JPEG XL", "jxl"},
    }};

    constexpr std::array<EnumPair, 6> kRegionModifiers = {{
        {"None", "none"},
        {"Super", "super"},
        {"Ctrl", "ctrl"},
        {"Alt", "alt"},
        {"Shift", "shift"},
        {"Space", "space"},
    }};

    constexpr std::array<EnumPair, 3> kSidebarModes = {{
        {"Icons only", "compact"},
        {"Icons and labels", "full"},
        {"Hidden", "none"},
    }};

    constexpr std::array<EnumPair, 2> kSearchPositions = {{
        {"Bottom", "bottom"},
        {"Top", "top"},
    }};

    constexpr std::array<EnumPair, 5> kAutoPasteModes = {{
        {"Automatic", "auto"},
        {"Off", "off"},
        {"Ctrl+V", "ctrl_v"},
        {"Ctrl+Shift+V", "ctrl_shift_v"},
        {"Shift+Insert", "shift_insert"},
    }};

    struct SyncedKey {
      std::string_view key;
      bool percent = false;
      std::span<const EnumPair> enumMap = {};
      bool stringInt = false;
    };

    constexpr auto kSyncedKeys = std::to_array<SyncedKey>({
        {"theme.mode", false, kThemeModes},
        {"theme.source", false, kThemeSources},
        {"theme.shell_mode", false, kShellThemeModes},
        {"theme.wallpaper_scheme", false, kWallpaperSchemes},
        {"theme.terminal_colors", false, kTerminalColors},
        {"theme.builtin", false},
        {"theme.pure_black_dark", false},
        {"theme.templates.enable_builtin_templates", false},
        {"shell.font_family", false},
        {"shell.corner_radius_scale", true},
        {"accessibility.font_scale", true},
        {"wallpaper.enabled", false},
        {"wallpaper.fill_mode", false, kWallpaperFillModes},
        {"wallpaper.automation.enabled", false},
        {"wallpaper.automation.interval_seconds", false},
        {"wallpaper.automation.order", false, kWallpaperOrders},
        {"wallpaper.transition_duration", false},
        {"desktop_widgets.grid.visible", false},
        {"desktop_widgets.grid.cell_size", false},
        {"desktop_widgets.grid.major_interval", false},
        {"control_center.width", false},
        {"control_center.sidebar", false, kSidebarModes},
        {"control_center.sidebar_section", false, kSidebarModes},
        {"control_center.calendar.show_events_card", false},
        {"control_center.media.show_visualizer", false},
        {"shell.launcher.width", false},
        {"shell.launcher.search_position", false, kSearchPositions},
        {"shell.launcher.auto_paste", false, kAutoPasteModes},
        {"shell.clipboard_auto_paste", false, kAutoPasteModes},
        {"shell.screenshot.format", false, kScreenshotFormats},
        {"shell.screenshot.region_modifier", false, kRegionModifiers},
        {"notification.width", false},
        {"audio.sound_theme", false},
        {"audio.spectrum_frame_rate", false, {}, true},
        {"system.monitor.cpu_poll_seconds", false},
        {"system.monitor.gpu_poll_seconds", false},
        {"system.monitor.disk_poll_seconds", false},
        {"system.monitor.memory_poll_seconds", false},
        {"system.monitor.network_poll_seconds", false},
        {"system.monitor.cpu_temp_sensor_path", false},
        {"system.monitor.cpu_usage_activity_threshold", false},
        {"system.monitor.cpu_usage_critical_threshold", false},
        {"system.monitor.gpu_usage_activity_threshold", false},
        {"system.monitor.gpu_usage_critical_threshold", false},
        {"system.monitor.gpu_vram_activity_threshold", false},
        {"system.monitor.gpu_vram_critical_threshold", false},
        {"system.monitor.ram_pct_activity_threshold", false},
        {"system.monitor.ram_pct_critical_threshold", false},
        {"system.monitor.swap_pct_activity_threshold", false},
        {"system.monitor.swap_pct_critical_threshold", false},
        {"system.monitor.disk_used_pct_activity_threshold", false},
        {"system.monitor.disk_used_pct_critical_threshold", false},
        {"system.monitor.disk_free_pct_activity_threshold", false},
        {"system.monitor.disk_free_pct_critical_threshold", false},
        {"system.monitor.cpu_temp_activity_threshold", false},
        {"system.monitor.cpu_temp_critical_threshold", false},
        {"system.monitor.gpu_temp_activity_threshold", false},
        {"system.monitor.gpu_temp_critical_threshold", false},
    });

    std::optional<std::string_view> toWireEnum(std::string_view ui, std::span<const EnumPair> map) {
      for (const auto& pair : map) {
        if (pair.ui == ui) {
          return pair.wire;
        }
      }
      return std::nullopt;
    }

    std::optional<std::string_view> fromWireEnum(std::string_view wire, std::span<const EnumPair> map) {
      for (const auto& pair : map) {
        if (pair.wire == wire) {
          return pair.ui;
        }
      }
      return std::nullopt;
    }

    const SyncedKey* findSyncedKey(std::string_view key) {
      const auto it = std::ranges::find(kSyncedKeys, key, &SyncedKey::key);
      return it == kSyncedKeys.end() ? nullptr : &(*it);
    }

    const nlohmann::json* lookupPath(const nlohmann::json& root, std::string_view dotted) {
      const nlohmann::json* cur = &root;
      std::size_t pos = 0;
      while (pos < dotted.size()) {
        if (!cur->is_object()) {
          return nullptr;
        }
        const auto dot = dotted.find('.', pos);
        const auto part = std::string(dotted.substr(pos, dot == std::string_view::npos ? dot : dot - pos));
        const auto it = cur->find(part);
        if (it == cur->end()) {
          return nullptr;
        }
        cur = &(*it);
        if (dot == std::string_view::npos) {
          break;
        }
        pos = dot + 1;
      }
      return cur;
    }

    nlohmann::json valueToJson(const Value& value, const SyncedKey& spec) {
      if (const auto* b = std::get_if<bool>(&value)) {
        return *b;
      }
      if (const auto* s = std::get_if<std::string>(&value)) {
        if (spec.stringInt) {
          try {
            std::size_t idx = 0;
            const int parsed = std::stoi(*s, &idx);
            if (idx == s->size()) {
              return parsed;
            }
          } catch (...) {
          }
          return nullptr;
        }
        if (!spec.enumMap.empty()) {
          if (const auto wire = toWireEnum(*s, spec.enumMap)) {
            return std::string(*wire);
          }
          return nullptr;
        }
        return *s;
      }
      if (const auto* n = std::get_if<int>(&value)) {
        return spec.percent ? nlohmann::json(static_cast<double>(*n) / 100.0) : nlohmann::json(*n);
      }
      return nullptr;
    }

    bool matchesJson(const nlohmann::json& lhs, const nlohmann::json& rhs) {
      if (lhs.is_number() && rhs.is_number()) {
        return std::abs(lhs.get<double>() - rhs.get<double>()) < 1e-6;
      }
      return lhs == rhs;
    }

    std::optional<int> boundedInt(double value, const Setting& field) {
      if (!std::isfinite(value)) {
        return std::nullopt;
      }
      const double clamped =
          std::clamp(std::round(value), static_cast<double>(field.minimum), static_cast<double>(field.maximum));
      return static_cast<int>(clamped);
    }
  } // namespace

  Store::Store(std::string socket) : m_socket(socket.empty() ? ipc::socketPath() : std::move(socket)) {}

  ipc::Deadline Store::deadline() { return std::chrono::steady_clock::now() + std::chrono::seconds(2); }

  bool Store::isSyncedKey(std::string_view key) { return findSyncedKey(key) != nullptr; }

  bool Store::hasSyncedKeysForPage(std::string_view pageId) {
    return std::ranges::any_of(kSyncedKeys, [pageId](const SyncedKey& spec) {
      return setting(spec.key).page == pageId;
    });
  }

  std::expected<nlohmann::json, std::string> Store::dump() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    return ipc::configDump(m_socket, deadline());
  }

  std::expected<nlohmann::json, std::string>
  Store::applyOverrides(const nlohmann::json& set, const nlohmann::json& unset, bool unsetAll) const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    return ipc::configOverrides(m_socket, set, unset, unsetAll, deadline());
  }

  std::expected<std::vector<std::string>, std::string> Store::paletteNames() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    auto reply = ipc::palettes(m_socket, deadline());
    if (!reply) {
      return std::unexpected(reply.error());
    }
    std::vector<std::string> names;
    names.reserve(reply->size());
    for (const auto& entry : *reply) {
      if (entry.is_object() && entry.contains("name") && entry["name"].is_string()) {
        names.push_back(entry["name"].get<std::string>());
      }
    }
    return names;
  }

  std::expected<nlohmann::json, std::string> Store::templates() const {
    if (m_socket.empty()) {
      return std::unexpected("pollen-desktop is not running");
    }
    return ipc::templates(m_socket, deadline());
  }

  std::expected<void, std::string> Store::hydrate(Model& model, const nlohmann::json& reply) {
    const auto effectiveIt = reply.find("effective");
    if (effectiveIt == reply.end() || !effectiveIt->is_object()) {
      return std::unexpected("config reply missing 'effective' object");
    }
    if (const auto baseIt = reply.find("base"); baseIt != reply.end() && baseIt->is_object()) {
      m_base = *baseIt;
    }
    m_overridden.clear();
    const auto overridesIt = reply.find("overrides");
    for (const auto& spec : kSyncedKeys) {
      if (overridesIt != reply.end() && lookupPath(*overridesIt, spec.key) != nullptr) {
        m_overridden.emplace(spec.key);
      }
      const auto* val = lookupPath(*effectiveIt, spec.key);
      if (val == nullptr) {
        continue;
      }
      const Setting& field = setting(spec.key);
      if (val->is_string()) {
        const auto s = val->get<std::string>();
        if (!spec.enumMap.empty()) {
          if (const auto ui = fromWireEnum(s, spec.enumMap)) {
            model.set(field, std::string(*ui));
          }
        } else {
          model.set(field, s);
        }
      } else if (val->is_boolean()) {
        model.set(field, val->get<bool>());
      } else if (spec.percent && val->is_number()) {
        if (const auto rounded = boundedInt(val->get<double>() * 100.0, field)) {
          model.set(field, *rounded);
        }
      } else if (spec.stringInt && val->is_number_integer()) {
        model.set(field, std::to_string(val->get<int>()));
      } else if (val->is_number()) {
        if (const auto rounded = boundedInt(val->get<double>(), field)) {
          model.set(field, *rounded);
        }
      }
    }
    return {};
  }

  std::expected<void, std::string> Store::load(Model& model) {
    auto dumped = dump();
    if (!dumped) {
      return std::unexpected(dumped.error());
    }
    return hydrate(model, *dumped);
  }

  std::expected<void, std::string> Store::save(const Model& model, std::string_view key) {
    const SyncedKey* spec = findSyncedKey(key);
    if (spec == nullptr) {
      return {};
    }
    const Setting& field = setting(key);
    const auto encoded = valueToJson(model.get(field), *spec);
    if (encoded.is_null()) {
      return std::unexpected("unsupported setting value type for " + std::string(key));
    }
    const auto* baseVal = lookupPath(m_base, key);
    const bool matchesBase = baseVal != nullptr && matchesJson(*baseVal, encoded);
    if (matchesBase) {
      if (!m_overridden.contains(key)) {
        return {};
      }
      auto res = applyOverrides(nlohmann::json(), nlohmann::json::array({std::string(key)}), false);
      if (!res) {
        return std::unexpected(res.error());
      }
      m_overridden.erase(m_overridden.find(key));
      return {};
    }
    auto res = applyOverrides(nlohmann::json{{std::string(key), encoded}}, nlohmann::json(), false);
    if (!res) {
      return std::unexpected(res.error());
    }
    m_overridden.emplace(key);
    return {};
  }

  std::expected<void, std::string> Store::resetPage(Model& model, std::string_view pageId) {
    nlohmann::json unset = nlohmann::json::array();
    for (const auto& spec : kSyncedKeys) {
      if (setting(spec.key).page == pageId) {
        unset.push_back(std::string(spec.key));
      }
    }
    if (unset.empty()) {
      return {};
    }
    auto res = applyOverrides(nlohmann::json(), unset, false);
    if (!res) {
      return std::unexpected(res.error());
    }
    return hydrate(model, *res);
  }

} // namespace pollen::desktop
