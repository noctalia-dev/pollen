#pragma once

#include "prompt/panel.h"

namespace pollen::desktop::recovery {

  enum class Choice { Waiting, Restart, Dismiss };

  class Dialog final : public prompt::Panel {
  public:
    explicit Dialog(WaylandConnection& connection);
    [[nodiscard]] Choice choice() const { return m_choice; }

  private:
    void keyboard(const KeyboardEvent& event) override;
    void close() override { m_choice = Choice::Dismiss; }

    InputArea* m_restart = nullptr;
    Choice m_choice = Choice::Waiting;
  };

} // namespace pollen::desktop::recovery
