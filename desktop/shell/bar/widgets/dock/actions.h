#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace umbriel {
  class DesktopState;
}
class WaylandConnection;
class ConfigService;
class ContextMenuPopup;
class InputArea;
class Widget;
struct ContextMenuControlEntry;
struct DockWidgetOptions;
struct PointerEvent;
struct wl_output;

namespace shell::dock {
  struct DockModel;
  struct Tile;

  class Actions {
  public:
    Actions(
        umbriel::DesktopState& platform, WaylandConnection& wayland, ConfigService& config, const DockModel& model,
        const DockWidgetOptions& options, const Widget& widget, wl_output* host
    );
    ~Actions();

    void activate(std::size_t index, bool primary = true);
    void close(std::size_t index);
    enum class WindowAction { Focus, Toggle, Minimize, Close };
    void actOnMember(std::size_t tile, std::size_t member, WindowAction action);
    void menu(std::size_t tile, InputArea& area);
    void overflowMenu(InputArea& area);
    bool onPointerEvent(const PointerEvent& event);
    bool open() const;
    void refresh();
    void dismiss();
    bool reorder(std::size_t from, std::size_t to);

    std::function<void()> onOpen;
    std::function<void()> onDismiss;
    std::function<void()> onReorderFailed;

  private:
    void act(const Tile& tile, WindowAction action, std::optional<std::size_t> member);
    void launch(std::size_t index, std::string action = {});
    void togglePin(const Tile& tile);
    void writePins(std::vector<std::string> pins, bool reordered);
    void show(InputArea& area, std::optional<std::size_t> tile);
    std::vector<ContextMenuControlEntry> entries();

    umbriel::DesktopState& m_platform;
    WaylandConnection& m_wayland;
    ConfigService& m_config;
    const DockModel& m_model;
    const DockWidgetOptions& m_options;
    const Widget& m_widget;
    wl_output* m_host;
    std::unique_ptr<ContextMenuPopup> m_popup;
    std::optional<std::size_t> m_menuTile;
    std::uint64_t m_menuGeneration = 0;
    std::uint64_t m_menuRevision = 0;
    std::uint32_t m_nextId = 0;
    std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
  };
} // namespace shell::dock
