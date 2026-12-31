#include "agent.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <fcntl.h>
#include <glib-unix.h>
#include <unistd.h>
#include <utility>

namespace pollen::pinentry {
  Agent::Agent(assuan_context_t context) : m_context(context) { watch(); }

  Agent::~Agent() {
    if (m_source) {
      g_source_remove(m_source);
    }
    // A late quality response must never be treated as the next top-level command.
    if (m_checking || m_disconnected) {
      assuan_set_flag(m_context, ASSUAN_FORCE_CLOSE, 1);
    }
  }

  void Agent::watch() {
    if (m_source) {
      g_source_remove(m_source);
    }
    auto events = static_cast<GIOCondition>(G_IO_HUP | G_IO_ERR | G_IO_NVAL);
    if (m_checking) {
      events = static_cast<GIOCondition>(events | G_IO_IN);
    }
    m_source = g_unix_fd_add(
        STDIN_FILENO, events,
        [](int, GIOCondition condition, gpointer data) -> gboolean {
          auto& agent = *static_cast<Agent*>(data);
          if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) {
            agent.m_disconnected = true;
          } else {
            agent.receive();
          }
          return G_SOURCE_CONTINUE;
        },
        this
    );
  }

  void Agent::checkQuality(std::string_view secret) {
    // Keep the estimate on one line without splitting UTF-8. pinentry-quality also checks the full reply.
    constexpr std::size_t maxBytes = 300;
    if (secret.size() > maxBytes) {
      const char* end = nullptr;
      g_utf8_validate(secret.data(), maxBytes, &end);
      secret = secret.substr(0, static_cast<std::size_t>(end - secret.data()));
    }
    std::array<char, ASSUAN_LINELENGTH> command{"QUALITY "};
    constexpr char hex[] = "0123456789ABCDEF";
    auto* out = command.data() + std::strlen(command.data());
    for (char ch : secret) {
      const auto byte = static_cast<unsigned char>(ch);
      if (byte < ' ' || ch == '+' || ch == '%') {
        *out++ = '%';
        *out++ = hex[byte >> 4];
        *out++ = hex[byte & 15];
      } else {
        *out++ = ch == ' ' ? '+' : ch;
      }
    }
    assuan_begin_confidential(m_context);
    const auto rc = assuan_inquire_ext(m_context, command.data(), 16, qualityReply, this);
    explicit_bzero(command.data(), command.size());
    assuan_end_confidential(m_context);
    if (rc) {
      m_disconnected = true;
      return;
    }
    m_checking = true;
    watch();
  }

  void Agent::receive() {
    // Partial lines must leave focus-loss, lock and timeout handling responsive (pinentry-quality).
    const int flags = fcntl(STDIN_FILENO, F_GETFL);
    if (flags < 0 || fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK) < 0) {
      m_disconnected = true;
      return;
    }
    int done = 0;
    const auto rc = assuan_process_next(m_context, &done);
    if (fcntl(STDIN_FILENO, F_SETFL, flags) < 0 || rc || done) {
      m_disconnected = true;
    } else if (!m_checking) {
      watch();
    }
  }

  gpg_error_t Agent::qualityReply(void* data, gpg_error_t error, unsigned char* buffer, std::size_t length) {
    auto& agent = *static_cast<Agent*>(data);
    agent.m_checking = false;
    if (!error && length) {
      const auto* start = reinterpret_cast<const char*>(buffer);
      int score = 0;
      const auto [end, ec] = std::from_chars(start, start + length, score);
      if (ec == std::errc{} && end == start + length) {
        agent.m_score = std::clamp(score, -100, 100);
      }
    }
    assuan_free(agent.m_context, buffer);
    return error;
  }

  std::optional<int> Agent::takeScore() { return std::exchange(m_score, std::nullopt); }

  gpg_error_t Agent::sendSecret(std::string_view secret, bool repeated) {
    if (repeated) {
      if (auto rc = assuan_write_status(m_context, "PIN_REPEATED", "")) {
        return rc;
      }
    }
    assuan_begin_confidential(m_context);
    auto result = assuan_send_data(m_context, secret.data(), secret.size());
    if (!result) {
      result = assuan_send_data(m_context, nullptr, 0);
    }
    assuan_end_confidential(m_context);
    return result;
  }
} // namespace pollen::pinentry
