#include "config/schema/config_schema.h"
#include "config/schema/engine.h"
#include "core/deferred_call.h"
#include "ipc/ipc_service.h"
#include "ipc/server.h"
#include "pollen-desktop-ipc/client.h"
#include "recording/recorder_service.h"
#include "test_check.h"

#include <poll.h>
#include <print>
#include <unistd.h>
#include <vector>

// Run the production command handlers and socket server without a compositor.
// Closing stdin exercises the same service teardown as quitting Desktop.
int main(int argc, char** argv) {
  namespace schema = pollen::desktop::config::schema;
  TEST_CHECK(argc == 2);
  ShellConfig shell;
  schema::Diagnostics diagnostics;
  schema::readInto(toml::parse(argv[1]), shell, schema::shellSchema(), "shell", diagnostics);
  TEST_CHECK(diagnostics.entries.empty());
  RecorderService recorder(shell.recording);
  IpcService commands;
  recorder.registerIpc(commands);
  recorder.setFeedback([](RecorderService::Mode, const RecorderService::Outcome& outcome, bool copyToClipboard) {
    std::println("{}", !outcome ? "failed" : copyToClipboard ? "saved-copy" : "saved");
  });
  pollen::desktop::DesktopIpcServer server(pollen::desktop::ipc::socketPath(), commands);
  TEST_CHECK(server.start());
  std::vector<pollfd> fds;
  for (;;) {
    fds.clear();
    fds.push_back({STDIN_FILENO, POLLIN, 0});
    fds.push_back({DeferredCall::wakeFd(), POLLIN, 0});
    server.addPollFds(fds);
    if (::poll(fds.data(), fds.size(), server.pollTimeoutMs()) < 0) {
      continue;
    }
    if (fds.front().revents) {
      break;
    }
    if (fds[1].revents) {
      DeferredCall::drainWakeFd();
      for (auto& callback : DeferredCall::takePending()) {
        callback();
      }
    }
    server.dispatchPoll(fds, 2);
  }
}
