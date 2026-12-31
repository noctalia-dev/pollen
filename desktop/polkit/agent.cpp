#include "app/shell_identity.h"
#include "i18n/i18n.h"
#include "polkit/dialog.h"
#include "prompt/loop.h"
#include "umbriel-ipc/event_poll_source.h"
#include "util/string_utils.h"
#include "wayland/wayland_connection.h"

#define POLKIT_AGENT_I_KNOW_API_IS_SUBJECT_TO_CHANGE
#include <charconv>
#include <clocale>
#include <cstdlib>
#include <filesystem>
#include <list>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <memory>
#include <optional>
#include <polkitagent/polkitagent.h>
#include <print>
#include <stdexcept>
#include <string_view>
#include <unistd.h>

namespace {
  using namespace pollen::desktop::polkit;

  std::string displayText(const char* raw) {
    if (!raw) {
      return {};
    }
    const auto text = std::string_view(raw).substr(0, 1024);
    const char* end = nullptr;
    g_utf8_validate(text.data(), static_cast<gssize>(text.size()), &end);
    return std::string(StringUtils::trimView(text.substr(0, static_cast<std::size_t>(end - text.data()))));
  }

  // Polkit decides which accounts may approve the action. Never add an
  // account of our own, even when the signed-in user is an administrator.
  PolkitUnixUser* accountFor(GList* identities) {
    PolkitUnixUser* selected = nullptr;
    for (auto* it = identities; it; it = it->next) {
      if (!POLKIT_IS_UNIX_USER(it->data)) {
        continue;
      }
      auto* user = POLKIT_UNIX_USER(it->data);
      const auto uid = polkit_unix_user_get_uid(user);
      if (uid < 0) {
        continue;
      }
      if (static_cast<uid_t>(uid) == getuid()) {
        return user;
      }
      if (!selected || uid == 0) {
        selected = user;
      }
    }
    return selected;
  }

  // The subject is the app asking for access. The caller can be a system
  // service making the check on its behalf. This is only an icon hint.
  std::string subjectProgram(PolkitDetails* details) {
    const char* value = details ? polkit_details_lookup(details, "polkit.subject-pid") : nullptr;
    if (!value) {
      return {};
    }
    const std::string_view text(value);
    int pid = 0;
    const auto [end, error] = std::from_chars(value, value + text.size(), pid);
    if (error != std::errc{} || end != value + text.size() || pid <= 0) {
      return {};
    }
    std::error_code ec;
    return std::filesystem::read_symlink(std::filesystem::path("/proc") / std::to_string(pid) / "exe", ec)
        .filename()
        .string();
  }

  class Request {
  public:
    Request(
        GTask* task, const char* action, const char* message, const char* icon, PolkitDetails* details,
        const char* cookie, GList* identities
    )
        : m_task(task), m_cookie(cookie) {
      m_challenge.message = displayText(message);
      if (m_challenge.message.empty()) {
        m_challenge.message = displayText(action);
      }
      m_challenge.program = subjectProgram(details);
      m_challenge.icon = displayText(icon);
      if (auto* user = accountFor(identities)) {
        m_uid = polkit_unix_user_get_uid(user);
        m_challenge.account = displayText(polkit_unix_user_get_name(user));
        if (m_challenge.account.empty()) {
          m_challenge.account = std::to_string(m_uid);
        }
      }
    }

    Request(const Request&) = delete;
    Request& operator=(const Request&) = delete;
    ~Request() {
      const bool accepted = m_state == State::Authorized && !cancelled();
      m_dialog.reset();
      stop();
      if (accepted) {
        g_task_return_boolean(m_task, TRUE);
      } else {
        g_task_return_new_error(m_task, POLKIT_ERROR, POLKIT_ERROR_CANCELLED, "Authentication cancelled");
      }
      g_object_unref(m_task);
    }

    bool cancelled() const {
      return g_cancellable_is_cancelled(g_task_get_cancellable(m_task)) || (m_dialog && m_dialog->cancelled());
    }

    bool finished() const { return m_uid < 0 || m_state == State::Authorized || cancelled(); }

    void update(WaylandConnection& connection) {
      if (!m_dialog) {
        m_dialog = std::make_unique<Dialog>(connection, m_challenge, [this](const char* answer) {
          if (finished() || m_state != State::Active || m_challenge.question.empty()) {
            return;
          }
          m_answered = true;
          m_challenge.failed = false;
          m_challenge.question.clear();
          m_challenge.notice.clear();
          polkit_agent_session_response(m_session, answer);
        });
      }
      // A rejected answer ends the PAM conversation. Start the next one after
      // its completion signal returns. Never loop on a failed helper startup.
      if (!m_session || (m_state == State::Rejected && m_answered)) {
        start();
      }
      if (m_dirty) {
        m_dialog->refresh();
        m_dirty = false;
      }
    }

  private:
    enum class State { Active, Authorized, Rejected };

    void stop() {
      if (!m_session) {
        return;
      }
      g_signal_handlers_disconnect_by_data(m_session, this);
      if (m_state == State::Active) {
        polkit_agent_session_cancel(m_session);
      }
      g_clear_object(&m_session);
    }

    void start() {
      if (finished()) {
        return;
      }
      stop();
      m_answered = false;
      m_state = State::Active;
      auto* user = polkit_unix_user_new(m_uid);
      m_session = polkit_agent_session_new(user, m_cookie.c_str());
      g_object_unref(user);
      g_signal_connect(m_session, "request", G_CALLBACK(question), this);
      g_signal_connect(m_session, "show-info", G_CALLBACK(notice), this);
      g_signal_connect(m_session, "show-error", G_CALLBACK(notice), this);
      g_signal_connect(m_session, "completed", G_CALLBACK(completed), this);
      polkit_agent_session_initiate(m_session);
    }

    static void question(PolkitAgentSession*, const char* prompt, gboolean echo, Request* self) {
      auto& form = self->m_challenge;
      form.echo = echo;
      form.question = displayText(prompt);
      if (form.question.empty() || form.question == "Password:") {
        form.question = i18n::tr("polkit.password");
      }
      self->m_dirty = true;
    }
    static void notice(PolkitAgentSession*, const char* text, Request* self) {
      self->m_challenge.notice = displayText(text);
      self->m_dirty = true;
    }
    static void completed(PolkitAgentSession*, gboolean success, Request* self) {
      self->m_state = success ? State::Authorized : State::Rejected;
      self->m_challenge.question.clear();
      if (!success) {
        self->m_challenge.failed = true;
        if (self->m_challenge.notice.empty()) {
          self->m_challenge.notice = i18n::tr("polkit.failed");
        }
      }
      self->m_dirty = true;
    }

    GTask* m_task;
    std::string m_cookie;
    int m_uid = -1;
    Challenge m_challenge;
    PolkitAgentSession* m_session = nullptr;
    std::unique_ptr<Dialog> m_dialog;
    bool m_answered = false;
    State m_state = State::Active;
    bool m_dirty = false;
  };

  struct Requests {
    std::list<Request> pending;
    bool unlocked = false;
  };
  struct PollenListener {
    PolkitAgentListener parent;
    Requests* requests;
  };
  struct PollenListenerClass {
    PolkitAgentListenerClass parent;
  };
  G_DEFINE_TYPE(PollenListener, pollen_listener, POLKIT_AGENT_TYPE_LISTENER)

  void pollen_listener_init(PollenListener*) {}

  void pollen_listener_class_init(PollenListenerClass* klass) {
    auto* listener = POLKIT_AGENT_LISTENER_CLASS(klass);
    listener->initiate_authentication = [](PolkitAgentListener* agent, const gchar* action, const gchar* message,
                                           const gchar* icon, PolkitDetails* details, const gchar* cookie,
                                           GList* identities, GCancellable* cancellable, GAsyncReadyCallback callback,
                                           gpointer data) {
      auto& requests = *reinterpret_cast<PollenListener*>(agent)->requests;
      if (!requests.unlocked) {
        g_task_report_new_error(
            agent, callback, data, nullptr, POLKIT_ERROR, POLKIT_ERROR_CANCELLED, "Session is locked"
        );
        return;
      }
      auto* task = g_task_new(agent, cancellable, callback, data);
      g_task_set_check_cancellable(task, FALSE);
      try {
        requests.pending.emplace_back(task, action, message, icon, details, cookie, identities);
      } catch (const std::exception&) {
        g_task_return_new_error(task, POLKIT_ERROR, POLKIT_ERROR_FAILED, "Cannot prepare authentication request");
        g_object_unref(task);
      }
    };
    listener->initiate_authentication_finish = [](PolkitAgentListener*, GAsyncResult* result, GError** error) {
      return g_task_propagate_boolean(G_TASK(result), error);
    };
  }

  int run() {
    g_autoptr(GError) error = nullptr;
    const auto* id = std::getenv("XDG_SESSION_ID");
    auto* subject =
        id && *id ? polkit_unix_session_new(id) : polkit_unix_session_new_for_process_sync(getpid(), nullptr, &error);
    if (!subject) {
      throw std::runtime_error(error->message);
    }
    WaylandConnection connection;
    Requests requests;
    namespace ipc = pollen::umbriel::ipc;
    auto locks = ipc::subscribeLock([&](std::optional<ipc::LockSnapshot> state) {
      requests.unlocked = state && state->state == ipc::LockState::Unlocked;
      if (!requests.unlocked) {
        // Cancel every conversation even if an unlock follows in the same batch of events.
        requests.pending.clear();
      }
    });
    auto* listener = static_cast<PollenListener*>(g_object_new(pollen_listener_get_type(), nullptr));
    listener->requests = &requests;
    auto* handle = polkit_agent_listener_register(
        POLKIT_AGENT_LISTENER(listener), POLKIT_AGENT_REGISTER_FLAGS_NONE, subject, nullptr, nullptr, &error
    );
    g_object_unref(subject);
    g_object_unref(listener);
    if (!handle) {
      // The authority reports duplicate registrations as a generic Failed error.
      if (g_error_matches(error, POLKIT_ERROR, POLKIT_ERROR_FAILED)
          && std::string_view(error->message).contains("already exists")) {
        return 0;
      }
      throw std::runtime_error(error->message);
    }

    std::unique_ptr<void, decltype(&polkit_agent_listener_unregister)> registration(
        handle, polkit_agent_listener_unregister
    );
    i18n::Service::instance().init();
    if (!connection.connect()) {
      throw std::runtime_error("Cannot connect to Wayland");
    }
    ipc::EventPollSource source(locks);
    bool dialogOpen = false;
    pollen::prompt::run(
        connection,
        [&] {
          requests.pending.remove_if([](const auto& request) { return request.finished(); });
          if (!requests.pending.empty()) {
            requests.pending.front().update(connection);
            dialogOpen = true;
          } else if (dialogOpen) {
            dialogOpen = false;
#ifdef __GLIBC__
            // Return unused renderer pages once the last dialog is gone, including after a session lock.
            malloc_trim(0);
#endif
          }
          return true;
        },
        &source
    );
    requests.pending.clear();
    return 0;
  }
} // namespace

int main() {
  try {
    std::setlocale(LC_ALL, "");
    setApplicationIdentity(shellApplicationIdentity());
    return run();
  } catch (const std::exception& e) {
    std::println(stderr, "pollen-polkit: {}", e.what());
    return 1;
  }
}
