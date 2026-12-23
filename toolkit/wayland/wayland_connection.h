#pragma once

#include "wayland/wayland_extension.h"
#include "wayland/wayland_outputs.h"
#include "wayland/wayland_seat.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

struct wl_compositor;
struct wl_display;
struct wl_output;
struct wl_registry;
struct wl_seat;
struct wl_shm;
struct wl_subcompositor;
struct xdg_wm_base;
struct wp_cursor_shape_manager_v1;
struct xdg_activation_v1;
struct zwp_text_input_manager_v3;
struct wp_fractional_scale_manager_v1;
struct umbriel_shell_material_manager_v1;
struct wp_viewporter;
class PopupGrabHost;
class TextInputService;

class WaylandConnection {
public:
  WaylandConnection();
  ~WaylandConnection();

  WaylandConnection(const WaylandConnection&) = delete;
  WaylandConnection& operator=(const WaylandConnection&) = delete;

  bool connect();

  // Delegate setters
  void setPointerEventCallback(WaylandSeat::PointerEventCallback callback);
  void setKeyboardEventCallback(WaylandSeat::KeyboardEventCallback callback);
  // Application observer, independent of TextInputService registration. Seat queries and
  // serials are updated first, then text-input focus, then this callback.
  void setKeyboardFocusCallback(WaylandSeat::KeyboardFocusCallback callback);
  void setKeyboardModifiersCallback(WaylandSeat::KeyboardModifiersCallback callback);
  void setKeyboardLayoutChangeCallback(WaylandSeat::KeyboardLayoutChangeCallback callback);
  void setTextInputService(TextInputService* textInputService);
  void setCursorShape(std::uint32_t serial, std::uint32_t shape);

  // Returns this connection's instance of T, constructing it from the connection on first use. A new
  // extension first receives every global advertised so far, in advertisement order, then each later
  // announcement. Before disconnecting the display the connection calls releaseGlobals() on every
  // extension, newest first.
  template <typename T> T& extension() {
    static_assert(std::is_base_of_v<WaylandExtension, T>);
    const std::type_index key(typeid(T));
    for (auto& [type, instance] : m_extensions) {
      if (type == key) {
        return static_cast<T&>(*instance);
      }
    }
    auto& created = static_cast<T&>(*m_extensions.emplace_back(key, std::make_unique<T>(*this)).second);
    replayGlobals(created);
    return created;
  }

  int repeatPollTimeoutMs() const;
  void repeatTick();
  void stopKeyRepeat();

  // Queries
  bool hasSubcompositor() const noexcept;
  bool hasXdgShell() const noexcept;
  bool hasFractionalScale() const noexcept;
  wp_fractional_scale_manager_v1* fractionalScaleManager() const noexcept;
  // Optional observer of grabbing popups on this connection.
  void setPopupGrabHost(PopupGrabHost* host) noexcept;
  PopupGrabHost* popupGrabHost() const noexcept;
  TextInputService* textInputService() const noexcept { return m_textInputService; }
  umbriel_shell_material_manager_v1* materials() const noexcept { return m_materials; }
  wp_viewporter* viewporter() const noexcept;
  wl_display* display() const noexcept;
  std::string describeDisplayError(int operationErrno = 0) const;
  wl_compositor* compositor() const noexcept;
  wl_seat* seat() const noexcept;
  wl_pointer* pointer() const noexcept;
  wl_shm* shm() const noexcept;
  wl_subcompositor* subcompositor() const noexcept;
  xdg_wm_base* xdgWmBase() const noexcept;
  WaylandOutputs& outputs() noexcept { return m_outputs; }
  const WaylandOutputs& outputs() const noexcept { return m_outputs; }

  bool hasXdgActivation() const noexcept;
  std::string requestActivationToken(wl_surface* surface) const;
  // Without a token from the launcher, requests one for this client's latest input.
  void activateSurface(wl_surface* surface, std::string token = {});

  wl_output* lastPointerOutput() const noexcept;
  wl_surface* lastPointerSurface() const noexcept;
  wl_surface* lastKeyboardSurface() const noexcept;
  std::uint32_t keyboardModifiers() const noexcept;
  bool hasPointerPosition() const noexcept;
  double lastPointerX() const noexcept;
  double lastPointerY() const noexcept;
  WaylandSeat::InputSource lastInputSource() const noexcept;
  std::string currentKeyboardLayoutName() const;
  std::vector<std::string> keyboardLayoutNames() const;
  WaylandSeat::LockKeysState keyboardLockKeysState() const;
  std::uint32_t lastInputSerial() const noexcept;
  wl_output* outputForSurface(wl_surface* surface) const noexcept;

  void registerSurfaceOutput(wl_surface* surface, wl_output* output);
  void notifySurfaceOutputEnter(wl_surface* surface, wl_output* output);
  void notifySurfaceOutputLeave(wl_surface* surface, wl_output* output);
  void unregisterSurface(wl_surface* surface);

  // Registry listener entrypoints
  static void
  handleGlobal(void* data, wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t version);
  static void handleGlobalRemove(void* data, wl_registry* registry, std::uint32_t name);

private:
  struct AdvertisedGlobal {
    std::uint32_t name = 0;
    std::string interface;
    std::uint32_t version = 0;
  };

  void bindGlobal(wl_registry* registry, std::uint32_t name, const char* interface, std::uint32_t version);
  void replayGlobals(WaylandExtension& extension);
  // An output about to be destroyed gets no leave events, so drop every reference to it here.
  void forgetOutput(const wl_output* output);
  void bindTextInputService();
  void cleanup();
  void logStartupSummary() const;

  wl_display* m_display = nullptr;
  wl_registry* m_registry = nullptr;
  wl_compositor* m_compositor = nullptr;
  wl_seat* m_seat = nullptr;
  wl_shm* m_shm = nullptr;
  wl_subcompositor* m_subcompositor = nullptr;
  xdg_wm_base* m_xdgWmBase = nullptr;
  wp_cursor_shape_manager_v1* m_cursorShapeManager = nullptr;
  xdg_activation_v1* m_xdgActivation = nullptr;
  wp_fractional_scale_manager_v1* m_fractionalScaleManager = nullptr;
  PopupGrabHost* m_popupGrabHost = nullptr;
  umbriel_shell_material_manager_v1* m_materials = nullptr;
  wp_viewporter* m_viewporter = nullptr;
  zwp_text_input_manager_v3* m_textInputManager = nullptr;
  TextInputService* m_textInputService = nullptr;
  WaylandOutputs m_outputs;
  std::unordered_map<wl_surface*, wl_output*> m_surfaceOutputMap;
  std::unordered_map<wl_surface*, std::vector<wl_output*>> m_surfaceOutputs;
  wl_output* m_lastPointerOutput = nullptr;
  WaylandSeat::PointerEventCallback m_pointerEventCallback;
  WaylandSeat::KeyboardFocusCallback m_keyboardFocusCallback;
  std::shared_ptr<int> m_aliveToken = std::make_shared<int>(0);

  WaylandSeat m_seatHandler;
  std::vector<AdvertisedGlobal> m_advertisedGlobals;
  std::vector<std::pair<std::type_index, std::unique_ptr<WaylandExtension>>> m_extensions;
};
