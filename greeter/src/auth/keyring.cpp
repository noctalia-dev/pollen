#include "auth/policy.h"

#include <security/pam_modules.h>
#include <string_view>

namespace {
  // The PAM policy skips exactly one optional provider on a mismatch. This condition
  // never reads a password or contributes to authentication (greeter-manager).
  int selected(pam_handle_t* handle, int count, const char** providers) {
    const auto* value = ::pam_getenv(handle, greeter::pam::kKeyring);
    if (value) {
      for (int i = 0; i < count; ++i) {
        if (std::string_view(value) == providers[i]) {
          return PAM_IGNORE;
        }
      }
    }
    return PAM_PERM_DENIED;
  }
} // namespace

extern "C" int pam_sm_authenticate(pam_handle_t* pamh, int, int argc, const char** argv) {
  return selected(pamh, argc, argv);
}

// Linux-PAM replays the original jumps during setcred and close_session. Returning
// the same error there would turn a skipped provider into a login failure (greeter-manager).
extern "C" int pam_sm_setcred(pam_handle_t*, int, int, const char**) { return PAM_IGNORE; }

extern "C" int pam_sm_chauthtok(pam_handle_t* pamh, int, int argc, const char** argv) {
  return selected(pamh, argc, argv);
}

extern "C" int pam_sm_open_session(pam_handle_t* pamh, int, int argc, const char** argv) {
  return selected(pamh, argc, argv);
}

extern "C" int pam_sm_close_session(pam_handle_t*, int, int, const char**) { return PAM_IGNORE; }
