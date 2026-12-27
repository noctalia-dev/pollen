#include "operations/history/parent_bindings.h"

#include "fs/file_error.h"
#include "i18n/i18n.h"
#include "operations/history/history_mount.h"
#include "operations/history/provider_copy_proof.h"

#include <algorithm>
#include <fcntl.h>
#include <utility>

namespace {
  using namespace luciole;
  namespace ph = provider_history;
  std::map<std::string, std::string> directoryAttributes(const Location& location, const CancelToken& token) {
    const auto value = ph::info(location, token);
    if (readIsSymlink(value.get()) || g_file_info_get_file_type(value.get()) != G_FILE_TYPE_DIRECTORY) {
      throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.parent-changed"));
    }
    std::map<std::string, std::string> result;
    for (const auto* name : {"id::file", "id::filesystem", "unix::mode", "unix::uid", "unix::gid"}) {
      if (g_file_info_has_attribute(value.get(), name)) {
        const luciole::GString text(g_file_info_get_attribute_as_string(value.get(), name));
        result.emplace(name, text.get());
      }
    }
    return result;
  }
} // namespace

void luciole::ParentBindings::bind(const Location& folder, const CancelToken& token) {
  if (std::ranges::any_of(m_bindings, [&](const auto& value) { return value.location == folder; })) {
    return;
  }
  Binding result{folder, {}, {}, {}};
  if (folder.isNative()) {
    result.native = checkedFd(::open(folder.nativePath()->c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
  } else {
    result.lease = gioFile(folder);
    result.attributes = directoryAttributes(folder, token);
  }
  m_bindings.push_back(std::move(result));
}

void luciole::ParentBindings::releaseIf(const std::function<bool(const Location&)>& unneeded) {
  std::erase_if(m_bindings, [&](const auto& binding) { return unneeded(binding.location); });
}

luciole::ParentBindings luciole::ParentBindings::duplicate() const {
  ParentBindings result;
  for (const auto& binding : m_bindings) {
    result.m_bindings.push_back(
        {binding.location, binding.native.valid() ? checkedFd(::fcntl(binding.native.get(), F_DUPFD_CLOEXEC, 0)) : Fd{},
         binding.lease ? GioPtr<GFile>(G_FILE(g_object_ref(binding.lease.get()))) : GioPtr<GFile>{}, binding.attributes}
    );
  }
  return result;
}

void luciole::ParentBindings::validate(const CancelToken& token) const {
  for (const auto& binding : m_bindings) {
    ph::check(token);
    if (binding.native.valid()) {
      const auto current = checkedFd(::open(binding.location.nativePath()->c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC));
      if (!sameIdentity(statFd(current.get()), statFd(binding.native.get()))) {
        throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.parent-replaced"));
      }
    } else if (directoryAttributes(binding.location, token) != binding.attributes) {
      throwFileError(FileErrorKind::Changed, i18n::tr("jobs.history.parent-changed"));
    }
  }
}

bool luciole::ParentBindings::usesMount(const HistoryMount& mount) const {
  return std::ranges::any_of(m_bindings, [&](const auto& binding) {
    return binding.native.valid() ? mount.contains(binding.native.get()) : mount.contains(binding.location);
  });
}
