#pragma once

#include "prompt/panel.h"

class Button;

namespace pollen::desktop::recovery {

  enum class Problem { Stopped, StoppedWithoutPlugins, Unresponsive };
  enum class Choice { Waiting, Restart, RestartWithoutPlugins, Reports, Dismiss };

  bool askToRestart();

  class RecoveryPanel : public prompt::Panel {
  protected:
    RecoveryPanel(WaylandConnection& connection, LayerSurfaceConfig config);
    void keyboard(const KeyboardEvent& event) override;
  };

  class Dialog final : public RecoveryPanel {
  public:
    Dialog(WaylandConnection& connection, Problem problem);
    [[nodiscard]] Choice choice() const { return m_choice; }

  private:
    void close() override { m_choice = Choice::Dismiss; }

    Button* m_troubleshooting = nullptr;
    Flex* m_options = nullptr;
    Choice m_choice = Choice::Waiting;
  };

} // namespace pollen::desktop::recovery
