#pragma once

#include "prompt/panel.h"

class Button;

namespace pollen::desktop::recovery {

  enum class Problem { Stopped, StoppedWithoutPlugins, Unresponsive };
  enum class Choice { Waiting, Restart, RestartWithoutPlugins, Dismiss };

  bool askToRestart();

  class Dialog final : public prompt::Panel {
  public:
    Dialog(WaylandConnection& connection, Problem problem);
    [[nodiscard]] Choice choice() const { return m_choice; }

  private:
    void keyboard(const KeyboardEvent& event) override;
    void close() override { m_choice = Choice::Dismiss; }

    Button* m_troubleshooting = nullptr;
    Flex* m_options = nullptr;
    Choice m_choice = Choice::Waiting;
  };

} // namespace pollen::desktop::recovery
