#pragma once

#include "app/page/active_popup.h"
#include "render/scene/input_dispatcher.h"
#include "ui/controls/context_menu.h"
#include "wayland/popup_surface.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace luciole {
  class WindowSurface;
} // namespace luciole
class AnimationManager;
class RenderContext;
class Renderer;
class TextInputService;
class WaylandConnection;
struct wl_output;
struct wl_surface;

// Whether a click outside a popup closes it. Menus and popovers use OutsideClick; forms keep Explicit so typed input
// is never lost to a stray click.
enum class PopupDismiss : std::uint8_t { Explicit, OutsideClick };

// Dialog width tiers: Small for one-field prompts and confirmations, Medium for forms and inspectors, Large for
// multi-pane editors. A dialog is never wider than the window minus the dialog margin on each side.
enum class DialogWidth : std::uint8_t { Small, Medium, Large };

// The page a popup belongs to, which runs its features' popup hooks.
class PagePopupHost {
public:
  virtual luciole::WindowSurface& popupParent() = 0;
  virtual InputDispatcher& popupParentDispatcher() = 0;
  // Before a popup opens; `menu` is null for a dialog or popover.
  virtual void popupOpening(ContextMenuControl* menu) = 0;
  // Before the content's own cleanup runs: closes the popups on top of this one.
  virtual void popupClosing() = 0;
  // The content is gone; its surface goes next.
  virtual void popupReleased() = 0;
  virtual void popupFocusChanged(InputArea* focused) = 0;
  // The tier a dialog opened with `tier` uses now.
  virtual DialogWidth dialogTier(DialogWidth tier) const = 0;
  // Before a dialog is measured at `width`.
  virtual void measuringDialog(float width, bool widthChanged) = 0;
  // Around each layout pass: before the surface is resized, before its content is arranged, and after.
  virtual void popupFrameStarting() = 0;
  virtual void arrangingPopup() = 0;
  virtual void popupArranged(Renderer& renderer) = 0;

protected:
  ~PagePopupHost() = default;
};

// The page's one popup: a context menu, popover or dialog with its surface, input and geometry. The surface and the
// content always open and close together, and close() is the only path that ends them.
class PagePopup {
public:
  PagePopup(
      PagePopupHost& host, WaylandConnection& connection, RenderContext& renderer, TextInputService& textInput,
      AnimationManager& animations
  );
  PagePopup(const PagePopup&) = delete;
  PagePopup& operator=(const PagePopup&) = delete;

  // Replaces the active popup with a menu or transient popover anchored at `anchor`.
  void show(
      std::unique_ptr<Flex> root, ContextMenuControl* menu, LayoutRect anchor, float width, float height,
      bool alignLeft = false
  );
  // Shows `root` as a modal dialog centered on the window, with a drop shadow, and focuses its first control.
  // Its height follows its content, capped by the window. While it stays open its top edge stays put, so
  // switching to a shorter or taller page or tab only moves the bottom edge.
  // `dismiss` OutsideClick closes it on a click outside, like a popover.
  void showDialog(std::unique_ptr<Flex> root, DialogWidth width, PopupDismiss dismiss = PopupDismiss::Explicit);
  // Closes the popup on the next main loop iteration, unless another one replaced it by then.
  void dismiss();
  // Closes the popup now.
  void close();

  // Null while no popup is shown.
  PopupSurface* surface() const { return m_surface.get(); }
  InputDispatcher& dispatcher() { return m_dispatcher; }
  const InputDispatcher& dispatcher() const { return m_dispatcher; }
  ActivePopup& content() { return m_content; }
  const ActivePopup& content() const { return m_content; }
  bool owns(const wl_surface* surface) const;
  bool dialogOpen() const { return m_dialogTier.has_value(); }
  PopupDismiss dismissal() const { return m_dismiss; }
  void requestLayout();

  // The content width a dialog of tier `width` gets in the window now; for content laid out at a fixed width.
  float dialogWidth(DialogWidth width) const;
  // Tallest a context menu popup may be: the height of the window's output, or of the window while that is unknown,
  // less a margin. Popups may extend past the window.
  float maxHeight() const;
  // Serial for a new popup grab: the last press, else the last input.
  std::uint32_t serial() const;
  void setSerial(std::uint32_t serial) { m_serial = serial; }
  // False while the workspace cannot show a popup for this page.
  bool available() const { return !m_available || m_available(); }
  void setAvailable(std::function<bool()> callback) { m_available = std::move(callback); }

  // Points text input at the popup while its window has keyboard focus.
  void takeTextInput();
  // The parent window was resized: a dialog follows it.
  void parentConfigured();
  void outputChanged(wl_output* output);

private:
  void
  open(std::unique_ptr<Flex> scene, ContextMenuControl* menu, PopupSurfaceConfig config, PopupDismiss dismissPolicy);
  PopupSurfaceConfig dialogGeometry(Flex& content);
  // Resizes, positions and arranges the dialog frame on its surface for the current window.
  void layoutDialogFrame();
  void layout();

  PagePopupHost& m_host;
  WaylandConnection& m_connection;
  RenderContext& m_renderer;
  TextInputService& m_textInput;
  AnimationManager& m_animations;
  std::function<bool()> m_available;
  std::uint32_t m_serial = 0;
  // The open dialog's tier; unset while a menu or nothing is shown.
  std::optional<DialogWidth> m_dialogTier;
  std::optional<std::pair<int, int>> m_dialogPosition;
  bool m_dialogResizePending = false;
  std::unique_ptr<PopupSurface> m_surface;
  PopupDismiss m_dismiss = PopupDismiss::OutsideClick;
  ActivePopup m_content;
  InputDispatcher m_dispatcher;
  std::shared_ptr<int> m_lifetime = std::make_shared<int>(0);
};
