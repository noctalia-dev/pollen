#include "shell/session/session_ipc.h"

#include "cli/schema_msg.h"
#include "ipc/ipc_service.h"
#include "shell/session/session_action_runner.h"

void registerSessionIpc(IpcService& ipc, SessionActionRunner& runner, ConfigService& /*config*/) {
  namespace msg = pollen::desktop::cli::msg;
  const auto bindAction = [&ipc,
                           &runner](const pollen::desktop::cli::Command& command, auto action, const char* error) {
    ipc.bind(command, [&runner, action, error](const IpcService::Args&) -> IpcService::Result {
      if (!(runner.*action)()) {
        return std::unexpected(error);
      }
      return {};
    });
  };
  bindAction(msg::sessionLock, &SessionActionRunner::lock, "lock failed");
  bindAction(msg::sessionSuspend, &SessionActionRunner::requestSuspendDetached, "suspend failed");
  bindAction(msg::sessionReboot, &SessionActionRunner::requestRebootDetached, "reboot failed");
  bindAction(msg::sessionShutdown, &SessionActionRunner::requestShutdownDetached, "shutdown failed");
}
