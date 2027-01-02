#pragma once

#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace greeter::pam {
  enum class Method { Interactive, Fingerprint, Face };

  inline constexpr auto kKeyring = "POLLEN_LOGIN_KEYRING";
  inline constexpr auto kPolicyDir = "/etc/pam.d";
  inline constexpr auto kLoginFingerprint = "pollen-login-fingerprint";
  inline constexpr auto kLoginFace = "pollen-login-face";
  inline constexpr auto kUnlockFingerprint = "pollen-unlock-fingerprint";
  inline constexpr auto kUnlockFace = "pollen-unlock-face";

  // Only an explicit system service opts into a separate authentication path.
  inline bool installed(const char* service, const char* directory = kPolicyDir, uid_t owner = 0) {
    struct stat policy{};
    return ::stat((std::string(directory) + "/" + service).c_str(), &policy) == 0
        && S_ISREG(policy.st_mode)
        && policy.st_uid == owner
        && !(policy.st_mode & (S_IWGRP | S_IWOTH))
        && policy.st_size > 0;
  }
} // namespace greeter::pam
