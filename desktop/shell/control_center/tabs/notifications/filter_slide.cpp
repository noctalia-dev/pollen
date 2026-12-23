#include "shell/control_center/tabs/notifications/filter_slide.h"

#include "render/animation/animation.h"
#include "shell/panel/panel_manager.h"
#include "ui/controls/virtual_list_view.h"
#include "ui/style.h"

#include <utility>

void NotificationFilterSlide::detach() {
  cancel();
  m_list = nullptr;
  m_baseX = 0.0F;
  m_baseY = 0.0F;
}

void NotificationFilterSlide::cancel() {
  if (m_list == nullptr) {
    return;
  }
  if (m_animId != 0) {
    if (AnimationManager* animations = m_list->animationManager(); animations != nullptr) {
      animations->cancel(m_animId);
    }
    m_animId = 0;
  }
  m_slideInPending = false;
  m_direction = 0;
  m_list->setPosition(m_baseX, m_baseY);
  m_list->setOpacity(1.0F);
}

void NotificationFilterSlide::start(int direction, std::function<void()> showRows) {
  cancel();
  AnimationManager* animations = m_list->animationManager();
  if (animations == nullptr) {
    showRows();
    return;
  }

  m_direction = direction;
  m_baseX = m_list->x();
  m_baseY = m_list->y();

  PanelManager::instance().requestFrameTick();
  m_animId = animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animFast), Easing::EaseOutCubic,
      [this](float progress) {
        apply(progress, false);
        PanelManager::instance().requestRedraw();
      },
      [this, showRows = std::move(showRows)] {
        m_animId = 0;
        m_slideInPending = true;
        showRows();
      },
      m_list
  );
}

void NotificationFilterSlide::onLayout() {
  if (m_animId == 0 && !m_slideInPending) {
    m_baseX = m_list->x();
    m_baseY = m_list->y();
  }

  if (m_slideInPending) {
    m_slideInPending = false;
    beginSlideIn();
  }
}

void NotificationFilterSlide::beginSlideIn() {
  AnimationManager* animations = m_list->animationManager();
  if (animations == nullptr) {
    return;
  }

  m_baseX = m_list->x();
  m_baseY = m_list->y();

  apply(0.0F, true);
  PanelManager::instance().requestFrameTick();
  m_animId = animations->animate(
      0.0F, 1.0F, static_cast<float>(Style::animFast), Easing::EaseOutCubic,
      [this](float progress) {
        apply(progress, true);
        PanelManager::instance().requestRedraw();
      },
      [this] {
        m_animId = 0;
        m_list->setPosition(m_baseX, m_baseY);
        m_list->setOpacity(1.0F);
      },
      m_list
  );
}

void NotificationFilterSlide::apply(float progress, bool slidingIn) {
  const float travel = m_list->parent()->width();
  if (travel <= 0.0F) {
    return;
  }

  const auto direction = static_cast<float>(m_direction);
  if (slidingIn) {
    m_list->setPosition(m_baseX + direction * travel * (1.0F - progress), m_baseY);
    m_list->setOpacity(0.7F + 0.3F * progress);
  } else {
    m_list->setPosition(m_baseX - direction * travel * progress, m_baseY);
    m_list->setOpacity(1.0F - 0.3F * progress);
  }
}
