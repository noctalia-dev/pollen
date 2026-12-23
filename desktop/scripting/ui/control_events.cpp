#include "scripting/ui/control_events.h"

#include <format>

namespace ui {

  void ControlEvents::openHover(const std::string& name, const std::string& key, const Node* owner) {
    if (m_hoveredOwner == owner) {
      return;
    }
    closeHover();
    m_hoveredCallback = name;
    m_hoveredKey = key;
    m_hoveredOwner = owner;
    ControlCallback callback{name, "true", key};
    callback.session = scripting::UiSession::HoverOpen;
    emit(callback);
  }

  void ControlEvents::closeHover() {
    if (m_hoveredOwner == nullptr) {
      return;
    }
    const std::string name = std::exchange(m_hoveredCallback, std::string{});
    const std::string key = std::exchange(m_hoveredKey, std::string{});
    m_hoveredOwner = nullptr;
    ControlCallback callback{name, "false", key};
    callback.session = scripting::UiSession::HoverClose;
    emit(callback);
  }

  void ControlEvents::releaseHover(const Node* owner) {
    if (owner != nullptr && owner == m_hoveredOwner) {
      closeHover();
    }
  }

  void ControlEvents::openPointer(const Node* owner, std::string leaveCallback, std::string streamKey) {
    if (m_pointerOwner == owner) {
      return;
    }
    closePointer();
    m_pointerLeaveCallback = std::move(leaveCallback);
    m_pointerStreamKey = std::move(streamKey);
    m_pointerOwner = owner;
    if (m_pointerLeaveCallback.starts_with(scripting::kUiHandlerPrefix)) {
      ControlCallback callback{m_pointerLeaveCallback};
      callback.session = scripting::UiSession::PointerOpen;
      emit(callback);
    }
  }

  void ControlEvents::closePointer() {
    if (m_pointerOwner == nullptr) {
      return;
    }
    const std::string name = std::exchange(m_pointerLeaveCallback, std::string{});
    const std::string key = std::exchange(m_pointerStreamKey, std::string{});
    m_pointerOwner = nullptr;
    if (!name.empty()) {
      ControlCallback callback{name, {}, {}, true, key};
      callback.session = scripting::UiSession::PointerClose;
      emit(callback);
    }
  }

  void ControlEvents::releasePointer(const Node* owner) {
    if (owner != nullptr && owner == m_pointerOwner) {
      closePointer();
    }
  }

  void ControlEvents::endPointer(const Node* owner) {
    if (owner != nullptr && owner == m_pointerOwner) {
      m_pointerOwner = nullptr;
      m_pointerLeaveCallback.clear();
      m_pointerStreamKey.clear();
    }
  }

  std::string ControlEvents::nextStreamKey(std::string_view prefix) {
    return std::format("{}:{}", prefix, ++m_streamSeq);
  }

} // namespace ui
