_desktop_ipc_json = dependency('nlohmann_json')
login_client = files('login.cpp')
_pollen_desktop_ipc = static_library('pollen-desktop-ipc', 'client.cpp', 'network.cpp',
  dependencies: [_desktop_ipc_json, ipc_transport_dep],
  cpp_args: pollen_cpp_args,
)
pollen_desktop_ipc_dep = declare_dependency(
  include_directories: include_directories('..'),
  dependencies: [_desktop_ipc_json, ipc_transport_dep],
  link_with: _pollen_desktop_ipc,
)
