#include "manager/session.h"

#include "manager/authorization.h"

#include <algorithm>
#include <cstdio>
#include <pwd.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace greeter::manager {
  const char* unavailablePolicy(const char* directory, uid_t owner) {
    for (const char* service : {kGreeter, kLogin}) {
      if (!pam::installed(service, directory, owner)) {
        return service;
      }
    }
    return nullptr;
  }

  namespace {
    const char* loginPolicy(Method method) {
      switch (method) {
      case Method::Interactive:
        return kLogin;
      case Method::Fingerprint:
        return pam::kLoginFingerprint;
      case Method::Face:
        return pam::kLoginFace;
      }
      std::unreachable();
    }

    bool wellFormed(std::string_view name) {
      return !name.empty()
          && name.size() <= 256
          && name.front() != '-'
          && std::ranges::none_of(name, [](unsigned char ch) {
               return ch <= ' ' || ch == ':' || ch == '/' || ch == 127;
             });
    }
  } // namespace

  bool unknownAccount(std::string_view name) { return wellFormed(name) && !::getpwnam(std::string(name).c_str()); }

  std::optional<Identity> identity(std::string_view name) {
    if (!wellFormed(name)) {
      return {};
    }
    const auto* entry = ::getpwnam(std::string(name).c_str());
    if (!entry
        || entry->pw_uid == 0
        || entry->pw_gid == 0
        || entry->pw_name != name
        || !entry->pw_dir
        || entry->pw_dir[0] != '/'
        || !entry->pw_shell) {
      return {};
    }
    return Identity{entry->pw_name, entry->pw_uid, entry->pw_gid, entry->pw_dir, entry->pw_shell};
  }

  PamSession::PamSession(Method method, int fd, int control, std::string_view keyring)
      : m_greeter(false), m_channel{fd, method} {
    if (method == Method::Interactive) {
      m_keyring = std::string(pam::kKeyring) + "=" + std::string(keyring);
    }
    if (method == Method::Interactive && control >= 0) {
      m_channel.requestFace = [control] {
        const auto request = Control::StartFace;
        return ::send(control, &request, sizeof(request), MSG_NOSIGNAL) == sizeof(request);
      };
    }
  }

  bool PamSession::check(int status) {
    m_status = m_channel.failed ? PAM_CONV_ERR : status;
    return m_status == PAM_SUCCESS;
  }

  bool PamSession::matches() const {
    const void* name = nullptr;
    return ::pam_get_item(m_handle, PAM_USER, &name) == PAM_SUCCESS && name && m_name == static_cast<const char*>(name);
  }

  bool PamSession::authorize(const Identity& user, const std::string& tty, const char* policyDir) {
    const auto* service = m_greeter ? kGreeter : loginPolicy(m_channel.method);
    if (m_handle || (!m_greeter && m_channel.fd < 0) || !pam::installed(service, policyDir, ::getuid())) {
      return false;
    }
    m_name = user.name;
    const auto conversation = m_channel.callback();
    pam_handle_t* handle = nullptr;
    if (::pam_start_confdir(service, m_name.c_str(), &conversation, policyDir, &handle) != PAM_SUCCESS) {
      return false;
    }
    m_handle = handle;
    if (!check(::pam_set_item(handle, PAM_TTY, tty.c_str()))
        // Only interactive logins select a provider. The provider gets its token from PAM (greeter-manager).
        || (!m_keyring.empty() && !check(::pam_putenv(handle, m_keyring.c_str())))
        || (!m_greeter && !check(::pam_authenticate(handle, PAM_DISALLOW_NULL_AUTHTOK)))
        || !matches()) {
      return false;
    }
    int status = ::pam_acct_mgmt(handle, 0);
    if (!m_greeter
        && m_channel.method == Method::Interactive
        && status == PAM_NEW_AUTHTOK_REQD
        && !m_channel.failed
        && matches()) {
      status = ::pam_chauthtok(handle, PAM_CHANGE_EXPIRED_AUTHTOK);
    }
    if (!check(status) || !matches()) {
      return false;
    }
    m_phase = Phase::Authorized;
    return true;
  }

  bool PamSession::open(const Session& session, int vt) {
    m_channel.fd = -1; // No more interactive prompts once the login UI has gone.
    if (m_phase != Phase::Authorized
        || !check(::pam_putenv(m_handle, m_greeter ? "XDG_SESSION_CLASS=greeter" : "XDG_SESSION_CLASS=user"))
        || !check(::pam_putenv(m_handle, "XDG_SEAT=seat0"))
        || !check(::pam_putenv(m_handle, ("XDG_VTNR=" + std::to_string(vt)).c_str()))) {
      return false;
    }
    for (const auto& entry : session.env) {
      if (!check(::pam_putenv(m_handle, entry.c_str()))) {
        return false;
      }
    }
    const int credentials = ::pam_setcred(m_handle, PAM_ESTABLISH_CRED);
    if (credentials == PAM_SUCCESS) {
      m_phase = Phase::Credentials;
    }
    if (!check(credentials) || !matches()) {
      return false;
    }
    const int opened = ::pam_open_session(m_handle, 0);
    if (opened == PAM_SUCCESS) {
      m_phase = Phase::Open;
    }
    return check(opened) && matches();
  }

  PamSession::~PamSession() {
    if (!m_handle) {
      return;
    }
    if (m_phase == Phase::Open && ::pam_close_session(m_handle, 0) != PAM_SUCCESS) {
      std::fputs("pollen-login: could not close PAM session\n", stderr);
    }
    if (m_phase >= Phase::Credentials && ::pam_setcred(m_handle, PAM_DELETE_CRED) != PAM_SUCCESS) {
      std::fputs("pollen-login: could not release credentials\n", stderr);
    }
    if (::pam_end(m_handle, m_status) != PAM_SUCCESS) {
      std::fputs("pollen-login: could not end PAM transaction\n", stderr);
    }
  }
} // namespace greeter::manager
