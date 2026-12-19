#include "umbriel/compositor_detect.h"

namespace compositors {

  CompositorKind detect() { return CompositorKind::Umbriel; }

  std::string_view name(CompositorKind /*kind*/) { return "Umbriel"; }

  std::string_view id(CompositorKind /*kind*/) { return "umbriel"; }

  std::string_view envHint() { return "umbriel"; }

} // namespace compositors
