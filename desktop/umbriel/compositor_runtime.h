#pragma once

#include <memory>

namespace compositors {

  namespace umbriel {
    class UmbrielRuntime;
  } // namespace umbriel

  class CompositorRuntimeRegistry {
  public:
    CompositorRuntimeRegistry();
    ~CompositorRuntimeRegistry();

    CompositorRuntimeRegistry(const CompositorRuntimeRegistry&) = delete;
    CompositorRuntimeRegistry& operator=(const CompositorRuntimeRegistry&) = delete;

    umbriel::UmbrielRuntime& umbriel() noexcept;
    const umbriel::UmbrielRuntime& umbriel() const noexcept;

  private:
    std::unique_ptr<umbriel::UmbrielRuntime> m_umbriel;
  };

} // namespace compositors
