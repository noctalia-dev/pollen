_ipc_json = dependency('nlohmann_json')
_umbriel_ipc = static_library('umbriel-ipc', 'client.cpp', 'event_connection.cpp',
  dependencies: [_ipc_json, ipc_transport_dep],
  cpp_args: pollen_cpp_args,
)
umbriel_ipc_dep = declare_dependency(
  include_directories: include_directories('..'),
  dependencies: [_ipc_json, ipc_transport_dep],
  link_with: _umbriel_ipc,
)
