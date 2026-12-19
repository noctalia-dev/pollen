#include "shell/session/session_ipc.h"

#include "cli/schema_msg.h"
#include "config/config_service.h"
#include "ipc/ipc_service.h"
#include "shell/session/session_action_runner.h"

void registerSessionIpc(IpcService& ipc, SessionActionRunner& runner, ConfigService& /*config*/) {
  ipc.bind(noctalia::cli::msg::session, [&runner](const std::string& args) -> std::string {
    if (args == "lock") {
      return runner.lock() ? "ok" : "error: lock failed";
    }
    if (args == "suspend") {
      return runner.requestSuspendDetached() ? "ok" : "error: suspend failed";
    }
    if (args == "reboot") {
      return runner.requestRebootDetached() ? "ok" : "error: reboot failed";
    }
    if (args == "shutdown" || args == "poweroff") {
      return runner.requestShutdownDetached() ? "ok" : "error: shutdown failed";
    }
    return "error: unknown session action";
  });
}
