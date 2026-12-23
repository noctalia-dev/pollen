#include "core/input/key_chord.h"
#include "core/input/key_modifiers.h"
#include "scripting/ui/control_events.h"
#include "scripting/ui/controls/control_context.h"
#include "scripting/ui/controls/control_type.h"
#include "scripting/ui/pixel_stream_view.h"
#include "scripting/ui/ui_tree.h"
#include "scripting/ui/ui_tree_props.h"
#include "util/string_utils.h"

#include <array>
#include <cstdint>
#include <format>
#include <linux/input-event-codes.h>
#include <string>
#include <utility>

namespace ui {
  namespace {

    // ui.pixelStream callback props, indexed by PixelStreamCallback.
    enum PixelStreamCallback : std::uint8_t {
      StreamMove,
      StreamDown,
      StreamUp,
      StreamCancel,
      StreamRightClick,
      StreamMiddleClick,
      StreamScroll,
      StreamTextInput,
      StreamKeyEvent,
      StreamCallbackCount,
    };
    constexpr std::array<const char*, StreamCallbackCount> kPixelStreamCallbackProps = {
        "onPointerMove", "onPointerDown", "onPointerUp", "onPointerCancel", "onRightClick",
        "onMiddleClick", "onScroll",      "onTextInput", "onKeyEvent",
    };

    class PixelStreamBinding {
    public:
      void operator()(const ControlContext& ctx, Node& node, const UiTreeNode& desired, Renderer&) {
        const double* width = numProp(desired, "width");
        const double* height = numProp(desired, "height");
        auto* view = static_cast<PixelStreamView*>(&node);
        view->setSize(
            width != nullptr ? ctx.scaled(*width) : view->width(),
            height != nullptr ? ctx.scaled(*height) : view->height()
        );
        const std::string* path = strProp(desired, "path");
        view->setPath(path != nullptr && !path->empty() ? ctx.resolvePath(*path) : std::string{});
        const double* radius = numProp(desired, "radius");
        view->setRadius(radius != nullptr ? std::max(0.0F, ctx.scaled(*radius)) : 0.0F);
        if (strProp(desired, "fit") == nullptr) {
          view->setFit(ImageFit::Contain);
        } else if (auto fit = parseImageFit(desired, "pixelStream")) {
          view->setFit(*fit);
        }
        syncCallbacks(ctx.events, *view, desired);
      }

    private:
      // Pointer and keyboard wiring. A left drag is a pointer session, so the
      // view's onPointerCancel is the session's closing callback.
      void syncCallbacks(ControlEvents& events, PixelStreamView& view, const UiTreeNode& desired) {
        std::array<std::string, StreamCallbackCount> names;
        for (std::size_t i = 0; i < names.size(); ++i) {
          if (const std::string* name = callbackProp(desired, kPixelStreamCallbackProps[i])) {
            names[i] = *name;
          }
        }
        if (names == m_callbacks) {
          return;
        }
        // A drag that began under the old callbacks ends under them.
        view.cancelDrag();
        m_callbacks = names;
        const std::string streamKey = events.nextStreamKey("pixel-stream");

        const auto wants = [&names](PixelStreamCallback callback) { return !names[callback].empty(); };
        std::uint32_t buttons = 0;
        if (wants(StreamDown) || wants(StreamUp) || wants(StreamCancel)) {
          buttons |= InputArea::buttonMask(BTN_LEFT);
        }
        if (wants(StreamRightClick)) {
          buttons |= InputArea::buttonMask(BTN_RIGHT);
        }
        if (wants(StreamMiddleClick)) {
          buttons |= InputArea::buttonMask(BTN_MIDDLE);
        }
        if (buttons != 0 || wants(StreamMove) || wants(StreamScroll)) {
          view.setPointerHandler(
              [&events, owner = static_cast<const Node*>(&view), stream = streamKey,
               names](const PixelStreamView::PointerEvent& event) {
                const auto coordinate = [](float value) { return std::format("{:.4F}", value); };
                // One coalescing stream per segment: a newer move may replace a queued one, but
                // never one queued before the press, release, or scroll that separates them.
                const std::string segment = std::format("{}:{}", stream, event.segment);
                const auto call = [&events, &names, &event, &coordinate](PixelStreamCallback callback) {
                  if (!names[callback].empty()) {
                    events.emit(ControlCallback{names[callback], coordinate(event.x), coordinate(event.y)});
                  }
                };
                switch (event.kind) {
                case PixelStreamView::PointerKind::Move:
                  if (!names[StreamMove].empty()) {
                    events.emit(
                        ControlCallback{names[StreamMove], coordinate(event.x), coordinate(event.y), true, segment}
                    );
                  }
                  break;
                case PixelStreamView::PointerKind::Down:
                  // The drag is a pointer session: if the view is dropped, rewired, or reset away
                  // mid-drag, closing the session still delivers onPointerCancel.
                  if (!names[StreamCancel].empty()) {
                    events.openPointer(owner, names[StreamCancel], segment);
                  }
                  call(StreamDown);
                  break;
                case PixelStreamView::PointerKind::Up:
                  events.endPointer(owner);
                  call(StreamUp);
                  break;
                case PixelStreamView::PointerKind::Cancel:
                  events.releasePointer(owner);
                  break;
                case PixelStreamView::PointerKind::RightClick:
                  call(StreamRightClick);
                  break;
                case PixelStreamView::PointerKind::MiddleClick:
                  call(StreamMiddleClick);
                  break;
                case PixelStreamView::PointerKind::Scroll:
                  if (!names[StreamScroll].empty()) {
                    events.emit(
                        ControlCallback{names[StreamScroll], std::format("{}", event.dx), std::format("{}", event.dy)}
                    );
                  }
                  break;
                }
              },
              buttons, wants(StreamScroll)
          );
        } else {
          view.setPointerHandler({}, 0, false);
        }

        if (wants(StreamTextInput) || wants(StreamKeyEvent)) {
          view.setKeyHandler([&events, text = names[StreamTextInput],
                              keyEvent = names[StreamKeyEvent]](const InputArea::KeyData& key) {
            // Composition previews are not input yet; Super chords belong to the compositor.
            if (key.preedit || (key.modifiers & KeyMod::Super) != 0) {
              return;
            }
            if (isPlainPrintableKey(key.utf32, key.modifiers, key.preedit)) {
              if (key.pressed && !text.empty()) {
                if (std::string utf8 = StringUtils::utf32ToUtf8(key.utf32); !utf8.empty()) {
                  events.emit(ControlCallback{text, std::move(utf8)});
                }
              }
              return;
            }
            if (keyEvent.empty()) {
              return;
            }
            if (std::string chord = keyChordToString(KeyChord{.sym = key.sym, .modifiers = key.modifiers});
                !chord.empty()) {
              events.emit(ControlCallback{keyEvent, std::move(chord), key.pressed ? "true" : "false"});
            }
          });
        } else {
          view.setKeyHandler({});
        }
      }

      std::array<std::string, StreamCallbackCount> m_callbacks; // last-wired targets, indexed by PixelStreamCallback
    };

  } // namespace

  std::span<const ControlType> pixelStreamControls() {
    static const std::array kTypes = {
        ControlType{
            .name = "pixel_stream",
            .props =
                {"height", "path", "radius", "fit", "onPointerMove", "onPointerDown", "onPointerUp", "onPointerCancel",
                 "onRightClick", "onMiddleClick", "onScroll", "onTextInput", "onKeyEvent"},
            .create = createDefault<PixelStreamView>,
            .binding = PixelStreamBinding{},
        },
    };
    return kTypes;
  }

} // namespace ui
