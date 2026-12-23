#include "app/build_info.h"

#include "pollen_git_revision.h"

namespace pollen::desktop::build_info {

  std::string_view version() noexcept { return POLLEN_VERSION; }

  std::string_view revision() noexcept { return POLLEN_GIT_REVISION; }

  std::string displayVersion() {
    std::string label(version());

    constexpr std::string_view unknownRevision = "unknown";
    const std::string_view rev = revision();
    if (!rev.empty() && rev != unknownRevision) {
      label += " (";
      label += rev;
      label += ')';
    }
    return label;
  }

} // namespace pollen::desktop::build_info
