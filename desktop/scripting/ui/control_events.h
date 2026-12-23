#pragma once

#include "scripting/ui_handler_table.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

class Node;

namespace ui {

  // A control callback fired by user interaction. `fn` is the plugin-global
  // function name from the callback prop (e.g. button onClick = "openDetails").
  // `arg1`/`arg2` carry the control's value as strings (toggle "true"/"false",
  // slider "0.5", input text, select index + text); empty for value-less
  // callbacks like button clicks. onHover sends state in `arg1` and the node's
  // `key` in `arg2`, so one handler can serve a whole keyed list. `coalesce`
  // is set for high-frequency streams (slider drag, input typing) where only
  // the latest value matters; `coalesceKey` groups callbacks that must
  // supersede one another in order (a graph's pointer move and pointer
  // leave), and defaults to `fn` when empty.
  struct ControlCallback {
    struct PointerContext {
      float x = 0.0F;
      float y = 0.0F;
      std::uint32_t serial = 0;
      std::uint32_t time = 0;
    };

    explicit ControlCallback(
        std::string fnName, std::string firstArg = {}, std::string secondArg = {}, bool coalesceStream = false,
        std::string coalesceStreamKey = {}
    )
        : fn(std::move(fnName)), arg1(std::move(firstArg)), arg2(std::move(secondArg)), coalesce(coalesceStream),
          coalesceKey(std::move(coalesceStreamKey)) {}

    std::string fn;
    std::string arg1;
    std::string arg2;
    bool coalesce = false;
    std::string coalesceKey;
    std::optional<PointerContext> pointerContext;
    scripting::UiSession session = scripting::UiSession::None;
  };

  // Delivers control callbacks to the plugin and tracks the open hover and pointer sessions.
  //
  // Both are state the plugin mirrors, so every opened session owes a closing
  // callback. The dispatcher only delivers leave to areas still in the scene, so
  // whoever drops, rewires or resets away a node closes its session here. Exactly
  // one node is hovered and one tracks the pointer at a time, so remembering the
  // node that opened each session is enough. Owners are only ever compared, never
  // dereferenced: the Node may already be freed.
  class ControlEvents {
  public:
    using Sink = std::function<void(const ControlCallback& callback)>;

    ControlEvents() = default;
    // Control handlers hold a reference to this object.
    ControlEvents(const ControlEvents&) = delete;
    ControlEvents& operator=(const ControlEvents&) = delete;

    void setSink(Sink sink) { m_sink = std::move(sink); }
    void emit(const ControlCallback& callback) const {
      if (m_sink) {
        m_sink(callback);
      }
    }

    void openHover(const std::string& name, const std::string& key, const Node* owner);
    void closeHover();
    // Closes the hover only if `owner` is the node currently reporting it, so
    // sibling nodes sharing one callback name do not close each other's hover.
    void releaseHover(const Node* owner);
    // Null when nothing is hovered.
    [[nodiscard]] const Node* hoverOwner() const noexcept { return m_hoveredOwner; }

    // A graph's pointer tracking or a pixel stream's drag. `leaveCallback` closes the session.
    void openPointer(const Node* owner, std::string leaveCallback, std::string streamKey);
    void closePointer();
    void releasePointer(const Node* owner);
    // Ends the owner's pointer session without delivering its leave/cancel callback (a drag that
    // finished normally).
    void endPointer(const Node* owner);
    [[nodiscard]] const Node* pointerOwner() const noexcept { return m_pointerOwner; }

    // A coalescing stream key. Never repeats, so a rebuilt or rewired control never inherits
    // a stream that still has an event queued.
    [[nodiscard]] std::string nextStreamKey(std::string_view prefix);

  private:
    Sink m_sink;
    // The node currently reporting hover, with the callback and key it opened with.
    std::string m_hoveredCallback;
    std::string m_hoveredKey;
    const Node* m_hoveredOwner = nullptr;
    // The node holding the pointer session, with the leave callback and
    // coalescing stream its wiring opened with.
    std::string m_pointerLeaveCallback;
    std::string m_pointerStreamKey;
    const Node* m_pointerOwner = nullptr;
    std::uint64_t m_streamSeq = 0;
  };

} // namespace ui
