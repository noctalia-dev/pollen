#include "core/application_identity.h"
#include "core/log.h"
#include "dialog.h"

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
  using pollen::pinentry::Request;

  struct Session {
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

  gpg_error_t getPin(assuan_context_t ctx, char*) {
    auto& state = session(ctx);
    Request request = state.request;
    state.request.error.clear();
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
      return pollen::pinentry::ask(request, [ctx](std::string_view secret) {
        assuan_begin_confidential(ctx);
        auto result = assuan_send_data(ctx, secret.data(), secret.size());
        if (!result) {
          result = assuan_send_data(ctx, nullptr, 0);
        }
        assuan_end_confidential(ctx);
        return result;
      });
    } catch (...) {
      return error(GPG_ERR_NO_PIN_ENTRY);
    }
  }

  bool serve(int output) {
    assuan_set_gpg_err_source(GPG_ERR_SOURCE_PINENTRY);
    assuan_context_t ctx = nullptr;
    if (assuan_new(&ctx)) {
      return false;
    }
    Session state;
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
        {"SETCANCEL", setField<&Request::cancel, true>},
        {"SETTIMEOUT", setTimeout},
        // No password cache. Discard the key identifier.
        {"SETKEYINFO", [](assuan_context_t, char*) -> gpg_error_t { return 0; }},
        {"GETPIN", getPin},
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
  setApplicationIdentity({.name = "pinentry-pollen", .envPrefix = "PINENTRY_POLLEN"});
  setLogLevel(LogLevel::Warn);
  std::signal(SIGPIPE, SIG_IGN);
  // Only the protocol may write to the agent, even when toolkit logging is enabled.
  const int output = fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
  if (output < 0 || dup2(STDERR_FILENO, STDOUT_FILENO) < 0) {
    return 1;
  }
  std::setlocale(LC_ALL, "");
  return serve(output) ? 0 : 1;
}
