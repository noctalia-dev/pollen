#include "auth/pam_protocol.h"
#include "auth/policy.h"

#include <climits>
#include <csignal>
#include <fcntl.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <sys/stat.h>

namespace {
  const char* scanPolicy(std::string_view path) {
    using namespace greeter::pam;
    for (const char* name : {kUnlockFace, kUnlockFingerprint}) {
      if (path == std::string(kPolicyDir) + "/" + name) {
        return name;
      }
    }
    return nullptr;
  }
} // namespace

// Keep both the policy checks and PAM inside the test's private directory.
extern "C" int __wrap_stat(const char* path, struct stat* info) {
  const auto* policy = scanPolicy(path);
  const int result = ::fstatat(AT_FDCWD, policy ? policy : path, info, 0);
  if (policy && result == 0 && info->st_uid == ::getuid()) {
    info->st_uid = 0;
  }
  return result;
}

// Some libc headers redirect stat to stat64 with large file support enabled.
extern "C" int __wrap_stat64(const char* path, struct stat* info) { return __wrap_stat(path, info); }

extern "C" int __wrap_access(const char* path, int mode) {
  const auto* policy = scanPolicy(path);
  return ::faccessat(AT_FDCWD, policy ? policy : path, mode, 0);
}

extern "C" int
__wrap_pam_start(const char* service, const char* user, const pam_conv* conversation, pam_handle_t** handle) {
  using namespace greeter::pam;
  char directory[PATH_MAX];
  const auto* owner = ::getpwuid(::getuid());
  const std::string_view name(service);
  if ((name != "pollen-test" && name != kUnlockFingerprint && name != kUnlockFace)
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
