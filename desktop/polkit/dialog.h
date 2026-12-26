#pragma once

#include "prompt/panel.h"

#include <functional>
#include <string>

class Button;
class Input;
class Label;

namespace pollen::desktop::polkit {
  struct Challenge {
    std::string message;
    std::string account;
    std::string program;
    std::string icon;
    std::string question;
    std::string notice;
    bool echo = false;
    bool failed = false;
  };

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
    Label* m_notice = nullptr;
  };
} // namespace pollen::desktop::polkit
