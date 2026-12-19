#include "umbriel/compositor_runtime.h"

#include "umbriel/umbriel_runtime.h"

namespace compositors {

  CompositorRuntimeRegistry::CompositorRuntimeRegistry() : m_umbriel(std::make_unique<umbriel::UmbrielRuntime>()) {}

  CompositorRuntimeRegistry::~CompositorRuntimeRegistry() = default;

  umbriel::UmbrielRuntime& CompositorRuntimeRegistry::umbriel() noexcept { return *m_umbriel; }

  const umbriel::UmbrielRuntime& CompositorRuntimeRegistry::umbriel() const noexcept { return *m_umbriel; }

} // namespace compositors
