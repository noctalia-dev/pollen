#pragma once

#include "scripting/plugin_manifest.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace control_center {
  enum class HomeCard {
    Clock,
    Battery,
    Weather,
    Calendar,
    Media,
    Profile,
    Volume,
    Microphone,
    Brightness,
    Spacer,
    System
  };
}

class ControlTile {
public:
  virtual ~ControlTile() = default;

  virtual void sync() {}
  virtual std::string defaultLabel() const = 0;
  virtual std::string status() const;
  virtual std::string_view disabledStatusKey() const { return "control-center.tiles.unavailable"; }
  virtual std::string_view detailTab() const { return {}; }
  virtual std::string displayIcon() const { return std::string(currentIcon()); }
  virtual std::string_view iconOn() const = 0;
  virtual std::string_view iconOff() const = 0;
  virtual bool isToggle() const { return false; }
  virtual bool enabled() const { return true; }

  virtual bool active() const { return false; }

  virtual void onClick() {}
  virtual std::function<void()> rightClickAction() { return {}; }
  struct ActiveAction {
    std::string_view glyph;
    std::string_view tooltipKey;
    std::function<void()> run;
  };
  virtual std::optional<ActiveAction> activeAction() { return std::nullopt; }
  // Return false to pass the wheel event to the column.
  virtual bool onScroll(int /*direction*/) { return false; }

  std::string_view currentIcon() const { return active() ? iconOn() : iconOff(); }
};

struct ControlCenterServices;
struct Config;

class ControlRegistry {
public:
  struct CatalogEntry {
    std::string id;
    std::string label;
    std::string icon;
    scripting::ControlPresentation presentation;
    bool available;
  };

  static std::vector<CatalogEntry> catalog(const Config& config);
  static std::optional<control_center::HomeCard> card(std::string_view id);
  static std::unique_ptr<ControlTile> createTile(std::string_view id, const ControlCenterServices& services);
};
