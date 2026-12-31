#include "agent.h"
#include "secret.h"
#include "tests/test_check.h"

#include <array>
#include <glib.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>

namespace {
  void writeReply(int fd, std::string_view text) {
    TEST_CHECK(write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size()));
  }

  gpg_error_t getPin(assuan_context_t context, char*) {
    const int peer = *static_cast<int*>(assuan_get_pointer(context));
    pollen::pinentry::Agent agent(context);
    constexpr std::string_view input = "a +%b";
    agent.checkQuality(input);
    TEST_CHECK(agent.checking());

    // Neither a partial line nor a score without END should block or finish the inquiry.
    for (const auto* part : {"D -", "40\n"}) {
      writeReply(peer, part);
      TEST_CHECK(g_main_context_iteration(nullptr, false));
      TEST_CHECK(agent.checking() && !agent.disconnected() && !agent.takeScore());
    }
    writeReply(peer, "END\n");
    TEST_CHECK(g_main_context_iteration(nullptr, false));
    TEST_CHECK(!agent.checking() && agent.takeScore() == -40);

    agent.checkQuality(input);
    writeReply(peer, "D 75\nEND\n");
    TEST_CHECK(g_main_context_iteration(nullptr, false));
    TEST_CHECK(!agent.checking() && agent.takeScore() == 75);

    // The quality estimate is bounded, but the final reply must contain the entire passphrase.
    const auto passphrase = std::string(299, 'a') + "éx +%b";
    for (const auto offset : {1U, 0U}) {
      agent.checkQuality(std::string_view(passphrase).substr(offset));
      writeReply(peer, "D 80\nEND\n");
      TEST_CHECK(g_main_context_iteration(nullptr, false));
      TEST_CHECK(!agent.checking() && agent.takeScore() == 80);
    }
    writeReply(peer, "BYE\n");
    return agent.sendSecret(passphrase, true);
  }
} // namespace

int main() {
  int pair[2];
  TEST_CHECK(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
  TEST_CHECK(dup2(pair[0], STDIN_FILENO) == STDIN_FILENO);
  assuan_context_t context = nullptr;
  TEST_CHECK(!pollen::pinentry::createContext(&context));
  assuan_fd_t pipes[] = {STDIN_FILENO, pair[0]};
  TEST_CHECK(!assuan_init_pipe_server(context, pipes));
  assuan_set_pointer(context, &pair[1]);
  TEST_CHECK(!assuan_register_command(context, "GETPIN", getPin, nullptr));
  TEST_CHECK(!assuan_accept(context));
  writeReply(pair[1], "GETPIN\n");
  TEST_CHECK(!assuan_process(context));
  assuan_release(context);

  std::array<char, 2048> buffer{};
  const auto size = read(pair[1], buffer.data(), buffer.size());
  TEST_CHECK(size > 0);
  const std::string_view wire(buffer.data(), static_cast<std::size_t>(size));
  TEST_CHECK(wire.contains("INQUIRE QUALITY a+%2B%25b\nINQUIRE QUALITY a+%2B%25b\n"));
  TEST_CHECK(wire.contains("INQUIRE QUALITY " + std::string(298, 'a') + "é\n"));
  TEST_CHECK(wire.contains("INQUIRE QUALITY " + std::string(299, 'a') + "\n"));
  TEST_CHECK(wire.contains("S PIN_REPEATED\nD " + std::string(299, 'a') + "éx +%25b\nOK\n"));
  close(pair[1]);
}
