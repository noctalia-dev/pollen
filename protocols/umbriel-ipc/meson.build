_ipc_json = dependency('nlohmann_json')
_umbriel_ipc = static_library('umbriel-ipc', 'client.cpp',
  dependencies: _ipc_json,
  cpp_args: pollen_cpp_args,
)
umbriel_ipc_dep = declare_dependency(
  include_directories: include_directories('..'),
  dependencies: _ipc_json,
  link_with: _umbriel_ipc,
)
