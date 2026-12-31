#pragma once

#include "polkit/challenge.h"
#include "prompt/panel.h"

#include <functional>

class Button;
class Input;
class Label;
class Spinner;

namespace pollen::desktop::polkit {
  class Dialog final : public prompt::Panel {
  public:
    Dialog(WaylandConnection& connection, const Challenge& challenge, std::function<void(const char*)> respond);
    ~Dialog() override;
    void refresh();
    [[nodiscard]] bool cancelled() const { return m_cancelled; }

  private:
    void keyboard(const KeyboardEvent& event) override;
    void close() override;
    void submit();

    const Challenge& m_challenge;
    std::function<void(const char*)> m_respond;
    bool m_cancelled = false;
    Input* m_answer = nullptr;
    Button* m_confirm = nullptr;
    Flex* m_status = nullptr;
    Spinner* m_spinner = nullptr;
    Label* m_notice = nullptr;
  };
} // namespace pollen::desktop::polkit
