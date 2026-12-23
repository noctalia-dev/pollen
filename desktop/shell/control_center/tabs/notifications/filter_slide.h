#pragma once

#include "render/animation/animation_manager.h"

#include <functional>

class VirtualListView;

// Slides the history list out when the filter changes and the new rows in from the other side.
// The rows must stay as they are while it is active.
class NotificationFilterSlide {
public:
  void attach(VirtualListView& list) { m_list = &list; }
  // Call while the list still exists.
  void detach();

  // `showRows` applies the new filter and requests a layout, once the old rows are out.
  // The direction is 1 when moving to a later filter and -1 otherwise.
  void start(int direction, std::function<void()> showRows);
  void cancel();
  bool active() const noexcept { return m_animId != 0; }
  // Call after the list was laid out. Starts the way in when new rows are waiting for it.
  void onLayout();

private:
  void beginSlideIn();
  void apply(float progress, bool slidingIn);

  VirtualListView* m_list = nullptr;
  AnimationManager::Id m_animId = 0;
  bool m_slideInPending = false;
  int m_direction = 0;
  float m_baseX = 0.0F;
  float m_baseY = 0.0F;
};
