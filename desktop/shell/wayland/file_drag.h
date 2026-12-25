#pragma once

#include "core/poll_source.h"
#include "core/timer_manager.h"
#include "shell/clipboard/clipboard_files.h"
#include "wayland/wayland_extension.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>

class ClipboardService;
class WaylandConnection;
struct wl_buffer;
struct wl_data_device;
struct wl_data_device_manager;
struct wl_data_offer;
struct wl_data_source;
struct wl_output;
struct wl_surface;

// The compositor delivers motion and release through wl_data_device once a drag has started.
class FileDrag final : public WaylandExtension, public PollSource {
public:
  struct Point {
    wl_output* output;
    float x;
    float y;
  };
  struct Drop {
    Point point;
    std::uint32_t serial;
    bool canCopy;
    bool canMove;
    std::optional<FileTransferAction> shortcut;
  };
  struct Handlers {
    std::function<std::optional<Point>(wl_surface*, float, float, bool)> target;
    std::function<void(std::optional<Point>)> preview;
    std::function<void(bool)> end;
    std::function<void(Drop, ClipboardFiles)> drop;
  };

  explicit FileDrag(WaylandConnection& connection);
  ~FileDrag() override;
  void onGlobal(wl_registry* registry, std::uint32_t name, std::string_view interface, std::uint32_t version) override;
  void releaseGlobals() override;
  void dispatch(const std::vector<pollfd>& fds, std::size_t startIdx) override;
  void bind(ClipboardService* clipboard, Handlers handlers);
  bool start(wl_surface* origin, std::uint32_t serial, const ClipboardFiles& files, const std::string& icon);
  void modifiersChanged();
  void complete(std::optional<FileTransferAction> action);

private:
  struct Offer;
  void doAddPollFds(std::vector<pollfd>& fds) override;
  void enter(wl_data_offer* offer, wl_surface* surface, std::uint32_t serial, float x, float y);
  void move(float x, float y);
  void leave();
  void drop();
  void endSource(wl_data_source* source, bool retire);
  void showIcon(bool visible);
  void deferExternalPreview();

  WaylandConnection& m_connection;
  ClipboardService* m_clipboard = nullptr;
  Handlers m_handlers;
  wl_data_device_manager* m_manager = nullptr;
  wl_data_device* m_device = nullptr;
  std::unique_ptr<Offer> m_next;
  std::unique_ptr<Offer> m_hover;
  std::unique_ptr<Offer> m_transfer;
  Timer m_timeout;
  Timer m_handoff;
  std::map<wl_data_source*, std::string> m_sources;
  wl_data_source* m_active = nullptr;
  wl_surface* m_icon = nullptr;
  wl_buffer* m_buffer = nullptr;
  bool m_visible = false;
};
