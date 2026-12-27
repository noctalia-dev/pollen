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
#include <map>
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
  class LoginPointer;
  class LockSurface;
  enum class Mode { Lock, Login };

  class Prompt {
  public:
    Prompt(
        Mode mode, WaylandConnection& wayland, RenderContext& render, const SessionPreferences& preferences,
        LoginPointer& pointer
    );
    ~Prompt();

    PollSource& auth();
    std::uint64_t revision() const { return m_revision; }
    void updateActive(bool active);
    void syncStart();
    bool complete() const { return m_stage == Stage::Done; }
    void addDisplay(LockSurface& surface);
    void removeDisplay(LockSurface& surface);
    void attach(LockSurface* surface);
    LockSurface* surface() const { return m_surface; }
    void pointerMoved();
    void pointer(const PointerEvent& event);
    void keyboard(const KeyboardEvent& event);
    void indicators();

  private:
    enum class Stage { Ready, Waiting, Question, Failed, Starting, Done };
    enum class AutoStart { OnFocus, OnPointer, None };
    enum class Picker { None, Account, Session };
    using Auth = std::variant<PamClient, GreetdClient>;

    struct Form {
      Flex* root = nullptr;
      Flex* form = nullptr;
      Label* scan = nullptr;
      Label* notice = nullptr;
      Label* question = nullptr;
      Input* answer = nullptr;
      Button* submit = nullptr;
      Button* cancel = nullptr;
      Label* layout = nullptr;
      Label* caps = nullptr;
      Input* username = nullptr;
      Button* accountButton = nullptr;
      Button* sessionButton = nullptr;
      Flex* choices = nullptr;
      Label* heading = nullptr;
      ContextMenuControl* menu = nullptr;
    };
    std::unique_ptr<Node> buildForm(Form& view);
    void buildSelectors(Form& view);
    void showPicker(Form& view);
    void refreshForm(Form& view);
    void updateIndicators(Form& view);
    void syncDisplays();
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
    // Only the live form is connected to input. The others never receive PAM answers.
    Form m_live;
    std::map<LockSurface*, Form> m_displays;
    std::unique_ptr<Node> m_detached;
    InputDispatcher m_dispatcher;
    AutoStart m_autoStart = AutoStart::OnFocus;
    Stage m_stage = Stage::Ready;
    std::uint64_t m_revision = 0;
    const Mode m_mode;
    Auth m_auth;

    const SessionPreferences& m_preferences;
    std::vector<Account> m_accounts;
    std::vector<Session> m_sessions;
    std::size_t m_account = 0;
    std::size_t m_session = 0;
    Picker m_picker = Picker::None;
    Timer m_answerTimeout;
  };
} // namespace greeter
