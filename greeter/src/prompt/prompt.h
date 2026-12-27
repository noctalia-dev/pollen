#pragma once

#include "auth/pam_client.h"
#include "core/timer_manager.h"
#include "login/greetd_client.h"
#include "login/session_preferences.h"
#include "login/sessions.h"
#include "render/render_target.h"
#include "render/scene/input_dispatcher.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

class Button;
class ContextMenuControl;
class Flex;
class Input;
class Label;
class WaylandConnection;
struct KeyboardEvent;
struct PointerEvent;

namespace greeter {
  class LockSurface;
  enum class Mode { Lock, Login };

  class Prompt {
  public:
    Prompt(Mode mode, WaylandConnection& wayland, RenderContext& render, const SessionPreferences& preferences);
    ~Prompt();

    PollSource& auth();
    std::uint64_t revision() const { return m_revision; }
    void updateActive(bool active);
    void syncStart();
    bool complete() const { return m_stage == Stage::Done; }
    void attach(LockSurface* surface);
    LockSurface* surface() const { return m_surface; }
    void pointer(const PointerEvent& event);
    void keyboard(const KeyboardEvent& event);
    void indicators();

  private:
    enum class Stage { Ready, Waiting, Question, Failed, Starting, Done };
    enum class Picker { None, Account, Session };
    using Auth = std::variant<PamClient, GreetdClient>;

    void buildSelectors();
    void selectSession();
    void open(Picker picker);
    void choose(std::size_t index);
    void revealChoice();
    void message(Message kind, std::string_view text);
    void status(std::string_view text, bool error = false);
    void refresh();
    void focus();
    void submit();
    void cancel();
    void activity();

    WaylandConnection& m_wayland;
    ScaledRenderer m_detachedRenderer;
    LockSurface* m_surface = nullptr;
    std::unique_ptr<Node> m_detached;
    Flex* m_root = nullptr;
    Flex* m_form = nullptr;
    Label* m_scan = nullptr;
    Label* m_notice = nullptr;
    Label* m_question = nullptr;
    Input* m_answer = nullptr;
    Button* m_submit = nullptr;
    Button* m_cancel = nullptr;
    Label* m_layout = nullptr;
    Label* m_caps = nullptr;
    InputDispatcher m_dispatcher;
    bool m_initial = true;
    Stage m_stage = Stage::Ready;
    std::uint64_t m_revision = 0;
    const Mode m_mode;
    Auth m_auth;

    const SessionPreferences& m_preferences;
    std::vector<Account> m_accounts;
    std::vector<Session> m_sessions;
    std::size_t m_account = 0;
    std::size_t m_session = 0;
    Input* m_username = nullptr;
    Button* m_accountButton = nullptr;
    Button* m_sessionButton = nullptr;
    Picker m_picker = Picker::None;
    Flex* m_choices = nullptr;
    Label* m_heading = nullptr;
    ContextMenuControl* m_menu = nullptr;
    Timer m_answerTimeout;
  };
} // namespace greeter
