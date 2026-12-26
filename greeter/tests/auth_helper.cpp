#include "auth/pam_protocol.h"

#include <climits>
#include <csignal>
#include <fcntl.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <sys/stat.h>

// Only the test executable wraps pam_start. Exercise the production helper against a private PAM stack.
extern "C" int
__wrap_pam_start(const char* service, const char* user, const pam_conv* conversation, pam_handle_t** handle) {
  char directory[PATH_MAX];
  const auto* owner = ::getpwuid(::getuid());
  if (std::string_view(service) != "pollen-test"
      || !owner
      || !user
      || std::strcmp(owner->pw_name, user) != 0
      || !::getcwd(directory, sizeof(directory))
      || ::access(service, R_OK) < 0) {
    return PAM_SERVICE_ERR;
  }
  sigset_t mask;
  struct stat nullDevice{};
  if (::sigprocmask(SIG_BLOCK, nullptr, &mask) != 0
      || ::sigismember(&mask, SIGTERM) != 0
      || ::fcntl(greeter::pam::kSocket, F_GETFD) != FD_CLOEXEC
      || ::stat("/dev/null", &nullDevice) < 0) {
    return PAM_SYSTEM_ERR;
  }
  for (int fd = 0; fd <= STDERR_FILENO; ++fd) {
    struct stat info{};
    if (::fstat(fd, &info) < 0 || info.st_rdev != nullDevice.st_rdev) {
      return PAM_SYSTEM_ERR;
    }
  }
  return ::pam_start_confdir(service, user, conversation, directory, handle);
}
