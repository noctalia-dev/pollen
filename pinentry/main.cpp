#include "agent.h"
#include "core/application_identity.h"
#include "core/log.h"
#include "dialog.h"
#include "pinentry_config.h"
#include "secret.h"

#include <assuan.h>
#include <charconv>
#include <clocale>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <glib.h>
#include <memory>
#include <print>
#include <string_view>
#include <sys/resource.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif
#include <unistd.h>

namespace {
  using pollen::pinentry::Prompt;
  using pollen::pinentry::Request;

  bool graphicalSession(int argc, char** argv) {
    for (const char* name : {"WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY"}) {
      if (const char* value = std::getenv(name); value && *value) {
        return true;
      }
    }
    if (const char* type = std::getenv("XDG_SESSION_TYPE");
        type && *type && std::string_view(type) != "tty" && std::string_view(type) != "unspecified") {
      return true;
    }
    for (int i = 1; i < argc; ++i) {
      const std::string_view arg(argv[i]);
      if (arg == "--display" || arg.starts_with("--display=") || arg.starts_with("-D")) {
        return true;
      }
    }
    return false;
  }

  void startTerminal(char** argv) {
    char path[] = PINENTRY_TERMINAL;
    if (!*path) {
      return;
    }
    // A distribution's alternatives link or wrapper may point back to this executable.
    constexpr auto guard = "PINENTRY_POLLEN_TERMINAL_ACTIVE";
    if (!std::getenv(guard) && setenv(guard, "1", 1) == 0) {
      char* original = argv[0];
      argv[0] = path;
      execv(path, argv);
      argv[0] = original;
    }
    std::println(stderr, "pinentry-pollen: could not start the configured terminal Pinentry");
  }

  struct Session {
    bool graphical;
    Request request;
    std::string defaultPrompt;
    std::string defaultOk;
    std::string defaultCancel;
  };

  Session& session(assuan_context_t ctx) { return *static_cast<Session*>(assuan_get_pointer(ctx)); }

  gpg_error_t error(gpg_err_code_t code) { return gpg_err_make(GPG_ERR_SOURCE_PINENTRY, code); }

  // Assuan escapes command arguments with %XX. Never interpret markup or open links in these strings.
  gpg_error_t setText(std::string& target, const char* line, bool mnemonic = false) {
    std::unique_ptr<char, decltype(&g_free)> decoded(g_uri_unescape_string(line, nullptr), g_free);
    if (!decoded || !g_utf8_validate(decoded.get(), -1, nullptr)) {
      return error(GPG_ERR_ASS_PARAMETER);
    }
    target = g_strstrip(decoded.get());
    if (mnemonic) {
      // GnuPG marks access keys with an underscore. A doubled underscore is literal.
      for (auto pos = target.find('_'); pos != std::string::npos && pos + 1 < target.size();
           pos = target.find('_', pos + 1)) {
        target.erase(pos, 1);
      }
    }
    return 0;
  }

  template <std::string Request::* field, bool mnemonic = false>
  gpg_error_t setField(assuan_context_t ctx, char* line) {
    return setText(session(ctx).request.*field, line, mnemonic);
  }

  // An empty label enables the control with its localized default.
  template <std::optional<std::string> Request::* field>
  gpg_error_t setOptionalLabel(assuan_context_t ctx, char* line) {
    std::string label;
    if (auto rc = setText(label, line, true)) {
      return rc;
    }
    session(ctx).request.*field = std::move(label);
    return 0;
  }

  gpg_error_t setTimeout(assuan_context_t ctx, char* line) {
    const std::string_view input(line);
    unsigned int seconds = 0;
    const auto [end, ec] = std::from_chars(input.data(), input.data() + input.size(), seconds);
    if (ec != std::errc{} || end != input.data() + input.size()) {
      return error(GPG_ERR_ASS_PARAMETER);
    }
    session(ctx).request.timeout = std::chrono::seconds(seconds);
    return 0;
  }

  gpg_error_t option(assuan_context_t ctx, const char* name, const char* value) {
    auto& state = session(ctx);
    const std::string_view key(name);
    if (key == "default-prompt") {
      return setText(state.defaultPrompt, value, true);
    }
    if (key == "default-ok") {
      return setText(state.defaultOk, value, true);
    }
    if (key == "default-cancel") {
      return setText(state.defaultCancel, value, true);
    }
    // A standalone Wayland prompt has no X11 parent or terminal and always requests exclusive input.
    if (key == "ttyname"
        || key == "ttytype"
        || key == "lc-ctype"
        || key == "lc-messages"
        || key == "display"
        || key == "xauthority"
        || key == "parent-wid"
        || key == "owner"
        || key == "grab"
        || key == "no-grab") {
      return 0;
    }
    return error(GPG_ERR_UNKNOWN_OPTION);
  }

  gpg_error_t reset(assuan_context_t ctx, char*) {
    auto& request = session(ctx).request;
    request = Request{.timeout = request.timeout};
    return 0;
  }

  gpg_error_t info(assuan_context_t ctx, char* line) {
    const std::string_view key(line);
    std::string answer;
    if (key == "pid") {
      answer = std::to_string(getpid());
    } else if (key == "version") {
      answer = PINENTRY_VERSION;
    } else if (key == "flavor") {
      answer = "pollen";
    } else {
      return error(GPG_ERR_ASS_PARAMETER);
    }
    return assuan_send_data(ctx, answer.data(), answer.size());
  }

  template <Prompt kind> gpg_error_t showPrompt(assuan_context_t ctx, char* line) {
    auto prompt = kind;
    if constexpr (kind == Prompt::Confirmation) {
      const std::string_view option(line);
      if (option == "--one-button") {
        prompt = Prompt::Message;
      } else if (!option.empty() && option != "--focus=ok" && option != "--focus=cancel") {
        return error(GPG_ERR_ASS_PARAMETER);
      }
    }
    auto& state = session(ctx);
    if (!state.graphical) {
      return error(GPG_ERR_NO_PIN_ENTRY);
    }
    Request request = state.request;
    state.request.error.clear();
    state.request.quality.reset();
    state.request.qualityHint.clear();
    if (prompt == Prompt::Passphrase) {
      state.request.repeat.reset();
    }
    if (request.prompt.empty()) {
      request.prompt = state.defaultPrompt;
    }
    if (request.confirm.empty()) {
      request.confirm = state.defaultOk;
    }
    if (request.cancel.empty()) {
      request.cancel = state.defaultCancel;
    }
    try {
      pollen::pinentry::Agent agent(ctx);
      return pollen::pinentry::ask(request, prompt, agent);
    } catch (...) {
      return error(GPG_ERR_NO_PIN_ENTRY);
    }
  }

  bool serve(int output, bool graphical) {
    assuan_context_t ctx = nullptr;
    if (pollen::pinentry::createContext(&ctx)) {
      return false;
    }
    Session state{.graphical = graphical};
    std::unique_ptr<assuan_context_s, decltype(&assuan_release)> server(ctx, assuan_release);
    assuan_set_pointer(ctx, &state);
    assuan_set_flag(ctx, ASSUAN_NO_LOGGING, 1);
    assuan_fd_t pipes[] = {STDIN_FILENO, output};
    if (assuan_init_pipe_server(ctx, pipes)
        || assuan_register_option_handler(ctx, option)
        || assuan_register_reset_notify(ctx, reset)) {
      return false;
    }
    const struct {
      const char* name;
      assuan_handler_t handler;
    } commands[] = {
        {"GETINFO", info},
        {"SETTITLE", setField<&Request::title>},
        {"SETDESC", setField<&Request::description>},
        {"SETERROR", setField<&Request::error>},
        {"SETPROMPT", setField<&Request::prompt, true>},
        {"SETOK", setField<&Request::confirm, true>},
        {"SETNOTOK", setField<&Request::decline, true>},
        {"SETCANCEL", setField<&Request::cancel, true>},
        {"SETREPEAT", setOptionalLabel<&Request::repeat>},
        {"SETREPEATERROR", setField<&Request::repeatError>},
        {"SETREPEATOK", setField<&Request::repeatOk>},
        {"SETQUALITYBAR", setOptionalLabel<&Request::quality>},
        {"SETQUALITYBAR_TT", setField<&Request::qualityHint>},
        {"SETTIMEOUT", setTimeout},
        // No password cache. Discard the key identifier.
        {"SETKEYINFO", [](assuan_context_t, char*) -> gpg_error_t { return 0; }},
        {"GETPIN", showPrompt<Prompt::Passphrase>},
        {"CONFIRM", showPrompt<Prompt::Confirmation>},
        {"MESSAGE", showPrompt<Prompt::Message>},
    };
    for (const auto& command : commands) {
      if (assuan_register_command(ctx, command.name, command.handler, nullptr)) {
        return false;
      }
    }
    return !assuan_accept(ctx) && !assuan_process(ctx);
  }
} // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::string_view(argv[1]) == "--version") {
    std::println("pinentry-pollen {}", PINENTRY_VERSION);
    return 0;
  }
  const rlimit limit{0, 0};
  if (setrlimit(RLIMIT_CORE, &limit) != 0) {
    return 1;
  }
#ifdef __linux__
  if (prctl(PR_SET_DUMPABLE, 0) != 0) {
    return 1;
  }
#endif
  // Protocol traces include individual key events, even for masked input.
  unsetenv("WAYLAND_DEBUG");
  unsetenv("ASSUAN_DEBUG");
  unsetenv("ASSUAN_FULL_LOGGING");
  // Choose once, before the Assuan greeting. Never retry a failed or cancelled prompt on another device.
  const bool graphical = graphicalSession(argc, argv);
  if (!graphical && argc > 0) {
    startTerminal(argv);
  }
  setApplicationIdentity({.name = "pinentry-pollen", .envPrefix = "PINENTRY_POLLEN"});
  setLogLevel(LogLevel::Warn);
  std::signal(SIGPIPE, SIG_IGN);
  // Only the protocol may write to the agent, even when toolkit logging is enabled.
  const int output = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
  if (output < 0 || dup2(STDERR_FILENO, STDOUT_FILENO) < 0) {
    return 1;
  }
  std::setlocale(LC_ALL, "");
  return serve(output, graphical) ? 0 : 1;
}
