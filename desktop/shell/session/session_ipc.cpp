#include "shell/session/session_ipc.h"

#include "cli/schema_msg.h"
#include "ipc/ipc_service.h"
#include "shell/session/session_action_runner.h"

void registerSessionIpc(IpcService& ipc, SessionActionRunner& runner, ConfigService& /*config*/) {
  ipc.bind(pollen::desktop::cli::msg::session, [&runner](const IpcService::Args& args) -> IpcService::Result {
    const auto action = args.positionals.front();
    if (action == "lock") {
      if (!runner.lock()) {
        return std::unexpected("lock failed");
      }
    } else if (action == "suspend") {
      if (!runner.requestSuspendDetached()) {
        return std::unexpected("suspend failed");
      }
    } else if (action == "reboot") {
      if (!runner.requestRebootDetached()) {
        return std::unexpected("reboot failed");
      }
    } else if (action == "shutdown") {
      if (!runner.requestShutdownDetached()) {
        return std::unexpected("shutdown failed");
      }
    } else {
      return std::unexpected("unknown session action");
    }
    return {};
  });
}
