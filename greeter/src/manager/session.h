#pragma once

#include "auth/pam_conversation.h"
#include "auth/policy.h"
#include "login/sessions.h"

#include <optional>
#include <string>
#include <string_view>

namespace greeter::manager {
  inline constexpr auto kGreeter = POLLEN_GREETER_PAM;
  inline constexpr auto kLogin = POLLEN_LOGIN_PAM;
  const char* unavailablePolicy(const char* directory = pam::kPolicyDir, uid_t owner = 0);

  struct Identity {
    std::string name;
    uid_t uid;
    gid_t gid;
    std::string home;
    std::string shell;
  };

  std::optional<Identity> identity(std::string_view name);
  // A well-formed name that belongs to no account (greeter-manager).
  bool unknownAccount(std::string_view name);

  // The worker retains the same PAM transaction from the first prompt until logout.
  class PamSession {
  public:
    enum class Role { Greeter, User, Fingerprint };
    PamSession(Role role, int fd)
        : m_role(role), m_channel{
                            fd,
                            role == Role::Fingerprint ? pam::SessionConversation::Mode::Fingerprint
                                                      : pam::SessionConversation::Mode::Interactive
                        } {}
    PamSession(const PamSession&) = delete;
    PamSession& operator=(const PamSession&) = delete;
    ~PamSession();

    bool authorize(const Identity& user, const std::string& tty, const char* policyDir = pam::kPolicyDir);
    bool open(const Session& session, int vt);
    char** environment() const { return ::pam_getenvlist(m_handle); }

  private:
    bool check(int status);
    bool matches() const;
    const Role m_role;
    pam::SessionConversation m_channel;
    pam_handle_t* m_handle = nullptr;
    std::string m_name;
    int m_status = PAM_SYSTEM_ERR;
    enum class Phase { Initial, Authorized, Credentials, Open };
    Phase m_phase = Phase::Initial;
  };
} // namespace greeter::manager
