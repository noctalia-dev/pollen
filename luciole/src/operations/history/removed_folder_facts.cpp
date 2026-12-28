#include "operations/history/removed_folder_facts.h"

#include "fs/file_error.h"
#include "fs/posix_fd.h"
#include "i18n/i18n.h"
#include "operations/transfer/transfer_copy.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/xattr.h>
#include <unistd.h>

std::shared_ptr<const luciole::RemovedFolderFacts> luciole::RemovedFolderFacts::capture(const Location& location) {
  if (!location.isNative()) {
    return {};
  }
  const auto fd = checkedFd(::open(location.nativePath()->c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
  auto result = std::make_shared<RemovedFolderFacts>();
  result->m_facts = statFd(fd.get());
  const auto count = ::flistxattr(fd.get(), nullptr, 0);
  if (count < 0 && errno != ENOTSUP && errno != EOPNOTSUPP) {
    throwErrno(errno);
  }
  if (count > 1024 * 1024) {
    throwFileError(FileErrorKind::Unsupported, i18n::tr("jobs.history.attributes-too-large"));
  }
  if (count > 0) {
    std::vector<char> names(static_cast<std::size_t>(count));
    if (::flistxattr(fd.get(), names.data(), names.size()) != count) {
      throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.attributes-changed"));
    }
    for (std::size_t offset = 0; offset < names.size();) {
      const auto length = ::strnlen(names.data() + offset, names.size() - offset);
      if (length == names.size() - offset) {
        throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.invalid-attributes"));
      }
      const std::string name(names.data() + offset, length);
      offset += length + 1;
      if (!name.starts_with("user.") && name != "system.posix_acl_access" && name != "system.posix_acl_default") {
        continue;
      }
      const auto size = ::fgetxattr(fd.get(), name.c_str(), nullptr, 0);
      if (size < 0) {
        throwErrno(errno);
      }
      if (size > 1024 * 1024) {
        throwFileError(FileErrorKind::Unsupported, i18n::tr("jobs.history.attribute-too-large"));
      }
      auto& value = result->m_attributes[name];
      value.resize(static_cast<std::size_t>(size));
      if (::fgetxattr(fd.get(), name.c_str(), value.data(), value.size()) != size) {
        throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.attributes-changed"));
      }
    }
  }
  transfer::requireUnchanged(result->m_facts, statFd(fd.get()));
  return result;
}

void luciole::RemovedFolderFacts::restore(const Location& location, const struct stat& expected) const {
  const auto fd = checkedFd(::open(location.nativePath()->c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC));
  const auto current = statFd(fd.get());
  transfer::requireUnchanged(expected, current);
  if ((current.st_uid != m_facts.st_uid || current.st_gid != m_facts.st_gid)
      && ::fchown(fd.get(), m_facts.st_uid, m_facts.st_gid) != 0) {
    throwErrno(errno);
  }
  if (::fchmod(fd.get(), m_facts.st_mode & 07777U) != 0) {
    throwErrno(errno);
  }
  // Newly created folders can inherit a different default ACL. Restore the recorded supported attributes.
  for (const auto* name : {"system.posix_acl_access", "system.posix_acl_default"}) {
    if (!m_attributes.contains(name)
        && ::fremovexattr(fd.get(), name) != 0
        && errno != ENODATA
        && errno != ENOTSUP
        && errno != EOPNOTSUPP) {
      throwErrno(errno);
    }
  }
  for (const auto& [name, value] : m_attributes) {
    if (::fsetxattr(fd.get(), name.c_str(), value.data(), value.size(), 0) != 0) {
      throwErrno(errno);
    }
  }
  const timespec times[]{m_facts.st_atim, m_facts.st_mtim};
  if (::futimens(fd.get(), times) != 0) {
    throwErrno(errno);
  }
  const auto restored = statFd(fd.get());
  if ((restored.st_mode & 07777U) != (m_facts.st_mode & 07777U)
      || restored.st_uid != m_facts.st_uid
      || restored.st_gid != m_facts.st_gid) {
    throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.ownership-lost"));
  }
}
